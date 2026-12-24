#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <DirectXMath.h>
#include "RHI/Handle.h"
#include "RHI/GraphicsConfig.h"   // kFrameCount (GPU 클러스터 통계 리드백 슬롯)
#include "RHI/PipelineTypes.h"
#include "RHI/RenderPassTypes.h"
#include "Graphics/VertexTypes.h"   // VertexFormat
#include "Graphics/TextureCache.h"
#include "Graphics/MotionTable.h"   // 속도 버퍼의 지난 프레임 오브젝트 표
#include "RHI/BindingTypes.h"   // BindingLayoutDesc (레이아웃 선언 사본)
#include "Scene/Material.h"
#include "Scene/Camera.h"   // 컬링 고정용 카메라 사본 (m_cullFreezeCamera)
#include "Scene/Light.h"
#include "Scene/Ocean.h"   // OceanWave (m_frameOcean)
#include "Scene/Lightning.h"   // LightningParams (번개 상태가 값 복사본을 들고 있음)
#include "Graphics/ShaderConstants.h"   // RainConstants (m_frameRain)
#include "Scene/PostProcessSettings.h"
#include "Scene/ShadowSettings.h"
#include "Scene/FogSettings.h"
#include "Scene/SsaoSettings.h"

struct UIDrawList;
struct UIAtlasImage;

namespace RHI
{
	class Device;
	class CommandList;
}
class Scene;
class DebugDraw;
struct SceneEnvironment;
class Mesh;
class GameObject;
struct DecalLook;             // Scene/Decal.h
class ParticleEmitter;
class TrailRenderer;
class Highlight;
class Dissolve;
struct PostParamsConstants;   // ShaderConstants.h
struct GpuLight;              // ShaderConstants.h (조명 하나의 GPU 배치)

// ImGui에서 바꾸는 렌더 설정. Material의 옵션과 합쳐져 PipelineStateDesc가 됨.
struct RenderSettings
{
	bool wireframe = false;
	bool cullBack = true;
	bool srgbOutput = true;     // 최종 출력(톤 패스의 RTV)을 sRGB 뷰로 씀. 끄면 감마 보정 없이 출력함 (비교용). 씬 패스는 FP16 선형이라 무관함
	int samplerOverride = -1;   // -1 = 재질 설정대로. 그 외 SamplerPreset 값으로 전부 덮어씀
	// 가우시안 블러를 컴퓨트 셰이더로 실행함 (BlurComputeShader.hlsl).
	// 끄면 풀스크린 PS (PostPixelShader 모드 1)로 그림.
	// 결과는 같아야 함 — 두 경로의 스크린샷 비교가 컴퓨트 RHI 의 검증임 (D3D12 0 픽셀, D3D11 1 픽셀 최하위 비트 차이).
	// 기본은 컴퓨트. 컴퓨트 PSO 를 만들 수 없으면(미지원 백엔드) 켜져 있어도 PS 로 감.
	// 씬 파일에 저장하지 않음 (에디터 Render Settings · --compute-blur=0 으로 PS).
	bool computeBlur = true;
	// 파티클 시뮬레이션 시간. 0 = 실제 경과 시간 (프레임 사이 시간, 0.1 초에서 자름).
	// 0 보다 크면 프레임마다 이 값만큼 진행 — 자동 검증(--particle-step=<초>)에서 스크린샷이 실행마다 같아지도록.
	// 씬 파일에 저장하지 않음.
	float particleFixedStep = 0.0f;
	// 알파 이미터를 뷰마다 정렬함. 끄면 생존 목록 순서로 그림 — 정렬 효과를 비교하는 검증용 (--particle-sort=0).
	bool particleSort = true;
	// 쉬는 이미터 건너뛰기 (docs/features/vfx-gpu-particles/particle-idle-skip-plan.html):
	// 살아 있는 입자가 없고 이번 프레임에 낼 입자도 없는 이미터를
	// 활성 목록에서 뺌 (시뮬레이션·정렬·그리기를 안 함).
	// 끄면 모든 이미터를 매 프레임 돌림 — 비교용 (--particle-idle-skip=0).
	bool particleIdleSkip = true;

	// 그림자 (켜고 끄는 스위치. 조명마다는 Light::castShadows) 와 노멀 매핑.
	// 그림자 값(바이어스·세기·노말 오프셋·직교 크기·거리)은 씬 파일에 들어가도록
	// SceneEnvironment::shadow 에 둠. 여기에는 켜고 끄는 스위치만 있음.
	bool shadows = true;
	bool normalMapping = true;

	// ---- 2·3단계 (docs/features/deferred-clustered-ssao/deferred-clustered-ssao-record.html) ----
	// 씬 파일에 저장하지 않음 — 렌더러 경로 스위치.
	// 디퍼드: 불투명 재질을 G-buffer 에 쓰고 풀스크린 패스 한 번으로 조명함.
	// 끄면 전부 포워드 (기존 경로, 정답 화면).
	// 켜져 있어도 G-buffer 에 못 담는 재질(unlit·블렌딩·투과·코팅 노멀 맵)과
	// 디버그 뷰 5(UV)는 포워드로 그림.
	// 에디터 Render Settings · --deferred=1|0.
	bool deferred = true;
	// 클러스터드 라이팅: 지역광을 화면 타일 × 깊이 슬라이스 상자(16 × 9 × 24)에 나눠 담고,
	// 픽셀은 자기 상자의 목록만 돎. 끄면 픽셀마다 조명 전부 (ShadeAllLights).
	// 포워드·디퍼드 둘 다에 적용. --clustered=1|0.
	bool clustered = true;
	// 클러스터 비닝을 컴퓨트 셰이더로 함 (타일 → 상자 2단계).
	// (docs/features/deferred-clustered-ssao/gpu-cluster-binning-record.html)
	// 끄면 CPU 비닝 (BuildClusters) — 결과 비교용.
	// 컴퓨트 파이프라인을 못 만들면 CPU 로 돌아감.
	// 에디터 Render Settings · --cluster-gpu=1|0.
	bool clusterGpu = true;
	// GPU 비닝의 1단계(화면 타일).
	// 끄면 상자 3456 개가 조명 전체를 직접 검사 (2단계 비닝의 효과 측정용). --cluster-tiles=1|0.
	bool clusterGpuTiles = true;
	// 3a: 그림자 타일을 "화면에 보이는 조명" 중 점수 높은 순으로 줌.
	// 끄면 예전처럼 씬 순서대로 앞에서부터. --shadow-priority=1|0.
	bool shadowPriority = true;
	// 인스턴싱 (docs/features/rhi-features/rhi-features-plan.html 3단계):
	// 같은 PSO·재질·메시·범위의 연속 항목을 DrawIndexedInstanced 한 번으로. --instancing=1|0.
	bool instancing = true;
	// GPU 컬링 (4단계): 메인 뷰의 인스턴스 배치를 컴퓨트가 컬링하고 간접 드로우로 그림.
	// 인스턴싱이 켜져 있어야 함. --gpu-culling=1|0.
	bool gpuCulling = false;
	// 가림 컬링 (2단계 Hi-Z, Graphics/RendererOcclusion.cpp): 벽 뒤에 완전히 가려진 물체를 메인 뷰 G-buffer 패스에서 뺌.
	// 디퍼드·인스턴싱이 켜져 있어야 하고, 켜진 프레임은 gpuCulling 을 쓰지 않음.
	// 화면은 끈 것과 같아야 함. --occlusion-culling=1|0.
	bool occlusionCulling = true;
	// 메시 LOD (docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html).
	// 씬의 MeshLod 연결대로 먼 오브젝트를 farMesh 로 그림 (카메라 뷰만, 그림자는 가까운 메시 그대로).
	// GPU 컬링 패스에는 적용되지 않음.
	// 끄면 연결을 무시함 (이 기능 전과 같은 화면). --mesh-lod=1|0.
	bool meshLod = true;
	// 메시 LOD 크로스페이드 (2단계): farDistance 를 가운데에 둔 전체 폭 fadeBand 구간(앞뒤 절반씩)에서
	// 두 메시를 디더로 나눠 그림. 끄면 farDistance 에서 바로 바꿈 (1단계).
	// 배치에 들 수 있는 항목만 (인스턴싱이 켜져 있어야 함, 강조·디졸브·블렌딩 항목은 바로 바꿈). --lod-fade=1|0.
	bool lodFade = true;
	// GPU 컬링 검증: 간접 인자를 몇 프레임 뒤 CPU 로 읽어 배치마다 CPU 컬링 수와 비교, 로그.
	// --verify-gpu-culling=1.
	bool verifyGpuCulling = false;
	// 그리기 목록 캐시 (docs/features/draw-list-cache/draw-list-cache-plan.html).
	// 구조가 그대로인 프레임에는 BuildDrawList 가 목록을 다시 만들지 않고,
	// Transform 이 바뀐 오브젝트와 컴포넌트가 붙은 오브젝트의 자세만 고침.
	// 끄면 매 프레임 전부 다시 만듦 (이 기능 전과 같음). --draw-list-cache=1|0.
	bool drawListCache = true;
	// 캐시 검증: 캐시를 쓸 수 있는 프레임마다 같은 프레임에 전부 다시 만든 결과와
	// m_objects·m_drawList·m_farItems·이미터·바다를 비트 단위로 비교해 로그 (느림).
	// --verify-draw-list-cache=1.
	bool verifyDrawListCache = false;
	// 검 궤적 (docs/features/sword-trail/sword-trail-plan.html): TrailRenderer 컴포넌트의 궤적을 기록하고 그림.
	// 끄면 기록도 그리기도 하지 않음 (이 기능 전과 같은 화면). --trails=1|0.
	bool trails = true;
	// 피부 SSS (docs/features/character-materials/character-materials-plan.html 3.5·4.5~4.7):
	// 디퍼드 프레임에서 피부 재질의 확산광만 화면에서 흐림.
	// 끄면 피부도 일반 재질과 같은 계산 (이 기능 전과 같은 화면). --sss=1|0.
	bool sss = true;
	// SSS 폭 배율: 1 = 커널의 mm 를 월드 mm 그대로 (사람 크기 캐릭터가 m 단위일 때).
	// 재질의 SSS 세기를 곱함. --sss-width=
	float sssWidth = 1.0f;
	// SSS 표본 수 (방향마다). 5~25 홀수. --sss-samples=
	int sssSamples = 25;
	// 피부 투과 (docs/features/character-materials/character-materials-stage5-plan.html 3.2).
	// 그림자 맵 깊이로 잰 두께만큼 역광이 비침.
	// 재질 skinTransmission 이 0 이면 계산하지 않음.
	// SSS 라이팅 변형 안에서만 돎 (SSS 를 끄면 같이 꺼짐). --sss-transmission=1|0.
	bool sssTransmission = true;
	// SSS 블러를 피부 물체의 화면 사각형으로 줄임 (stage5-plan 3.6).
	// 스키닝 메시는 경계를 몰라 화면 전체. --sss-rect=1|0.
	bool sssRect = true;
	// 머리카락을 G-buffer 로 그려 라이팅 패스에서 셰이딩 (SSAO 를 받음, stage5-plan 3.7).
	// 끄면 포워드 머리카락 PS. --hair-deferred=1|0.
	// 바꾸면 그리기 목록을 다시 만듦 (항목의 deferred·G-buffer PSO 가 바뀜).
	bool hairDeferred = true;
	// 머리카락 디더 알파 (docs/features/character-materials/character-materials-plan.html 3.4):
	// TAA 가 켜진 뷰에서 머리카락 재질의 알파 문턱값을 픽셀·프레임마다 바뀌는 잡음으로.
	// 끄거나 TAA 가 꺼지면 알파 컷아웃 그대로. --hair-dither=1|0.
	bool hairDither = true;
	// 스페큘러 AA (Tokuyoshi·Kaplanyan 2019).
	// (docs/features/taa-adaptive/taa-flicker-detection-plan.html 12장)
	// 노멀이 픽셀 안에서 많이 바뀌는 곳의 GGX α² 에 min(2σ²(|∂n/∂x|² + |∂n/∂y|²), κ) 를 더해
	// 좁은 하이라이트가 픽셀 사이에서 깜빡이지 않게 함.
	//   --specular-aa=0|1
	//   --specular-aa-variance=
	//   --specular-aa-max=
	bool specularAA = true;
	float specularAAVariance = 0.15915494f;   // 1 / 2π (논문 값)
	float specularAAMax = 0.18f;
	// 낙뢰 (docs/features/lightning/lightning-plan.html): Lightning 컴포넌트의 번개 띠를 그림.
	// 끄면 시간·그리기·번쩍임 모두 안 함 (이 기능 전과 같은 화면). --lightning=1|0.
	bool lightning = true;
	// 낙뢰 조명 번쩍임 (2단계): 임시 점광원과 IBL·앰비언트·하늘 배율. 끄면 띠만 그림. --lightning-flash=1|0.
	bool lightningFlash = true;
	// 측정용: 번개 띠를 TAA 앞(후처리 맨 앞)에 그림 — TAA 가 가늘고 밝은 선을 얼마나 지우는지 재는 비교용
	// (docs/features/lightning/lightning-plan.html 4.5). --lightning-pre-taa=1.
	bool lightningPreTaa = false;
	// SSAO 켜짐 덮어쓰기: −1 = 씬 파일 값 (environment.ssao.enabled), 0 = 끔, 1 = 켬.
	// --ssao= 실행 인자가 씀 (저장하지 않음).
	int ssaoOverride = -1;
	// 모션 블러 켜짐 덮어쓰기: −1 = 씬 파일 값 (environment.post.motionBlurEnabled), 0 = 끔, 1 = 켬.
	// --motion-blur= (저장하지 않음).
	int motionBlurOverride = -1;
	// 모션 블러 기준 fps 덮어쓰기 (−1 = 씬 값, 0 = 맞추지 않음). --motion-blur-fps= (저장하지 않음).
	float motionBlurFpsOverride = -1.0f;
	// 모션 블러 길이 보정에 쓰는 프레임 시간 덮어쓰기 (초, 0 = 실제 값).
	// 자동 검증이 실행 속도와 무관한 결과를 얻도록 --frame-dt=.
	// 에디터 재생의 scene.Update dt 도 이 값을 씀 (EditorApp::OnUpdate).
	float frameDeltaOverride = 0.0f;
	// TAA 켜짐 덮어쓰기 (−1 = 씬 값, --taa=) 와 지터
	// (끄면 TAA 가 같은 위치를 계속 섞음 — 배관 검증용, --taa-jitter=0).
	int taaOverride = -1;
	bool taaJitter = true;
	// TAA 속도 비중 덮어쓰기 (저장하지 않음). 음수 = 씬 값 (environment.post.taa*).
	// (docs/features/taa-adaptive/taa-velocity-feedback-plan.html)
	//   --taa-velocity-feedback=0|1
	//   --taa-feedback=고정 비중
	//   --taa-feedback-still=
	//   --taa-feedback-moving=
	//   --taa-feedback-speed=픽셀/프레임
	int taaVelocityFeedbackOverride = -1;
	float taaFeedbackOverride = -1.0f;
	float taaFeedbackStillOverride = -1.0f;
	float taaFeedbackMovingOverride = -1.0f;
	float taaFeedbackSpeedOverride = -1.0f;
	// TAA 깜빡임 감지 덮어쓰기 (저장하지 않음). 음수 = 씬 값.
	// (docs/features/taa-adaptive/taa-flicker-detection-plan.html)
	//   --taa-flicker=0|1
	//   --taa-flicker-gamma=γmax
	//   --taa-flicker-debug=1  표시: TAA 결과 대신 깜빡임 값 f 를 빨강으로 그림 (TAA 는 그대로 돎)
	int taaFlickerOverride = -1;
	float taaFilterOverride = -100.0f;   // --taa-filter=폭 (0 = 끔). −100 = 씬 값
	float taaFilterMinBlendOverride = -1.0f;   // --taa-filter-min=0~1. 음수 = 씬 값
	float taaFlickerGammaOverride = -1.0f;
	bool taaFlickerDebug = false;
	// TSR 식 누적·업스케일 (docs/features/tsr/tsr-plan.html, RendererTsr.cpp). 저장하지 않음.
	//   renderScale             메인 뷰를 이 배율로 그리고 TSR 이 출력 크기로 올림 (0.25~1, 1 = 업스케일 없음).
	//                           1 보다 작으면 TAA 를 꺼도 TSR 이 돎 (지터 누적이 업스케일을 함).
	//                           디버그 뷰에서는 1. --render-scale=
	//   taaModeOverride         −1 = 씬 값 (environment.post.taaMode), 0 = 옛 TAA, 1 = TSR. --tsr=0|1
	//   tsrLock · tsrDepthClip  잠금 (가는 선·점) · 깊이 거절 (드러난 곳).
	//                           --tsr-lock=0|1, --tsr-depth=0|1
	//   tsrReactive             반응 마스크 배율 (효과 패스 전후 톤매핑 색 차 × 배율, 최대 0.9, 0 = 끔).
	//                           --tsr-reactive=
	//   tsrDebug                0 끔, 1 잠금 기여, 2 깊이 거절, 3 반응, 4 깜빡임 — 결과 대신 빨강으로 그림
	//                           (히스토리는 그대로). --tsr-debug=
	//   tsrMipBias              재질 밉 바이어스 = log2(렌더 스케일) + 이 값 (TSR 이 도는 프레임만).
	//                           --tsr-mip-bias=
	float renderScale = 1.0f;
	int taaModeOverride = -1;
	bool tsrLock = true;
	bool tsrDepthClip = true;
	float tsrReactive = 1.0f;
	int tsrDebug = 0;
	float tsrMipBias = 0.0f;
	// 피사계 심도 덮어쓰기 (docs/features/dof/dof-plan.html, 저장하지 않음).
	// 음수 = 씬 값 (environment.post.dof*).
	//   --dof=0|1
	//   --dof-fstop=N
	//   --dof-focus=m            수동 거리
	//   --dof-focus-mode=manual|point|object
	//   --dof-focus-point=u,v
	//   --dof-focus-object=이름  씬에서 이 이름의 첫 오브젝트 (오브젝트 방식으로)
	//   --dof-fit=0|1
	//   --dof-rings=2..4
	//   --dof-speed=1/초
	int dofOverride = -1;
	float dofFStopOverride = -1.0f;
	float dofFocusOverride = -1.0f;
	int dofFocusModeOverride = -1;
	float dofFocusPointOverrideX = -1.0f;
	float dofFocusPointOverrideY = -1.0f;
	std::string dofFocusObjectName;
	int dofFitOverride = -1;
	int dofRingsOverride = -1;
	float dofSpeedOverride = -1.0f;
	// 화면 공간 반사 덮어쓰기 (docs/features/puddle-water/puddle-water-plan.html, 저장하지 않음).
	// 음수 = 씬 값 (environment.post.ssr*).
	//   --ssr=0|1, --ssr-steps=N, --ssr-roughness=거칠기 상한, --ssr-thickness=m
	int ssrOverride = -1;
	int ssrStepsOverride = -1;
	float ssrRoughnessOverride = -1.0f;
	float ssrThicknessOverride = -1.0f;
	// 바다 파도 시간 고정 (초, 음수 = 실제 시간).
	// 스크린샷이 실행마다 같아지고 바다 속도가 카메라 속도만 남음 (뷰 17 검정) — --ocean-time=.
	float oceanTimeOverride = -1.0f;
	// 비 시간 고정 (초, 음수 = 실제 시간).
	// 빗줄기·튐·물결이 실행마다 같고 젖음은 바로 목표값 — --rain-time= (docs/features/rain/rain-plan.html).
	float rainTimeOverride = -1.0f;
	// 웅덩이 파동 (docs/features/puddle-water/puddle-water-plan.html 4.5, 저장하지 않음).
	//   --rain-waves=0|1               음수 = 씬 값 Rain::waves
	//   --rain-wave-step=1             프레임마다 정확히 한 걸음 (--rain-time 이 있어도 같음)
	//   --rain-wave-test=circle|pulse  시험용 발 (1 = 반지름 1.5 m 원을 1.2 m/s 로 도는 발,
	//                                  2 = 첫 걸음에 한 번만 누르는 발)
	//   --rain-wave-test-at=x,z        시험용 발 위치, 기본 0,0
	//   --rain-wave-halflife=초        음수 = 씬 값
	int rainWavesOverride = -1;
	bool rainWaveFixedStep = false;
	int rainWaveTest = 0;
	float rainWaveTestX = 0.0f;
	float rainWaveTestZ = 0.0f;
	float rainWaveHalfLifeOverride = -1.0f;
	// 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html, 저장하지 않음).
	// 끄면 b0 프로브 수 0 — 반사가 하늘 큐브로 돌아감 (비교·검증용, --reflection-probes=0|1).
	// 찍기도 하지 않음.
	bool reflectionProbes = true;
	// 측정용: 매 프레임 프로브 하나를 다시 찍음
	// (캡처 GPU 시간을 --avg-frames 구간에 잡기 위해, --reflection-probe-recapture=1). 저장하지 않음
	bool probeRecaptureEveryFrame = false;
	// 디퍼드 데칼 (docs/features/decal/decal-plan.html, 저장하지 않음).
	// 끄면 데칼 패스를 통째로 건너뜀 (비교·검증용, --decals=0|1)
	bool decals = true;

	// 디버그 뷰 번호와 깊이 뷰의 범위(월드 단위).
	//   0      조명
	//   1      알베도
	//   2      월드 노멀
	//   3      깊이
	//   4      그림자 계수
	//   5      UV
	//   6      금속성/거칠기
	//   7      AO
	//   8      캐스케이드
	//   9      F0
	//   10     클리어코트
	//   11     월드 위치
	//   12     기하 노멀
	//   13     SSAO
	//   14     클러스터 조명 수
	//   15     클러스터 슬라이스
	//   16     속도
	//   17     속도 오차
	//   18     비: R = 비를 맞음, G = 젖음, B = 웅덩이
	//   19~22  캐릭터 재질
	//   23     피사계 심도 CoC (DOF 가 켜진 뷰만): R = 앞 반경 / 64, B = 뒤 반경 / 64,
	//          G = 허용 착란원 안이면 0.5 아니면 원래 밝기 × 0.2
	//   24     SSR (SSR 이 켜진 디퍼드 뷰만): R = 신뢰도, G = 대상 픽셀, B = 맞은 거리 / 최대 거리
	//   25     웅덩이 파동: R = 높이 (+) × 100, B = 높이 (−) × 100, G = 시뮬레이션 물 칸 0.5 / 벽 0
	//   26     반사 프로브: R = 프로브 무게 합, G = 덮임 (프로브 알파 × 무게), B = 0
	int debugView = 0;
	float debugDepthRange = 60.0f;

	// 본 디버그 표시 (스킨 메시만. 재생 중에는 Animator 의 포즈, 편집 모드에서는 기본 자세):
	// 0 끔, 1 본 선 + 관절 십자, 2 = 1 + 조인트 로컬 축(X 빨강·Y 초록·Z 파랑).
	// 깊이 테스트 없이 메시 위에 그림. 에디터는 Render Settings 와 B 키, 게임은 B 키(끔 → 1 → 2 → 끔).
	int debugBones = 0;
};

// 씬을 그림. 씬 데이터는 갖지 않고 입력으로 받음.
//
// 소유하는 것: 셰이더 핸들, 상수버퍼 핸들, BindingLayout 네 개(프레임/오브젝트/재질/후처리)와
// ResourceSet, PSO Desc의 고정 부분, Mesh → GPU 버퍼 캐시, Material → GPU 재질 캐시,
// 텍스처 캐시(TextureCache), 샘플러 프리셋, 그림자 맵, 뷰 타깃(색·깊이·HDR).
// 전부 핸들이므로 이 헤더와 .cpp에는 D3D 타입이 없음.
//
// 구현 파일은 모두 24개(Renderer*.cpp)이고, 아래 일곱은 그중 일부임:
//   Renderer.cpp          초기화, 셰이더 표, 프레임 흐름(Render), 드로우 목록·컬링, GPU 캐시, PSO
//   RendererShadow.cpp    그림자 뷰 계산(방향광·CSM·스팟·포인트), 아틀라스 패스
//   RendererTargets.cpp   뷰 타깃(메인·카메라 미리보기) 생성·해제, UI 패스
//   RendererPost.cpp      HDR 구간 후처리(블러·블룸), 톤 패스, 단계별 썸네일
//   RendererDeferred.cpp  디퍼드: G-buffer 생성, G-buffer 패스 → 라이팅 패스 → 포워드 패스, 관련 PSO (2단계)
//   RendererClusters.cpp  조명 경계 구, 메인 카메라 컬링·그림자 우선순위 (3a), 클러스터 비닝·업로드 (3b)
//   RendererSsao.cpp      SSAO 타깃·커널·패스 (5단계)
//   (설계·읽는 순서: docs/features/deferred-clustered-ssao/deferred-clustered-ssao-record.html)
//
// 모든 GPU 명령은 Device::GetCommandList() 를 거침. 프레임은 아래 순서의 렌더 패스로 이루어짐.
//   1. ShadowPass   깊이 전용. 지역광 아틀라스(2048²)와 CSM 아틀라스(2048²)에
//                   뷰(조명·캐스케이드·큐브 면)마다 뷰포트를 바꿔 그림
//   2. MainPass     FP16 HDR 텍스처 + 깊이
//   3. TonemapPass  노출·ACES·sRGB → 씬 뷰 텍스처 또는 백버퍼.
//                   톤매핑은 셰이더 끝이 아니라 별도 패스임
//   4. [PreviewPass → PreviewTonemapPass]
//                   카메라 미리보기용 (Hierarchy 에서 카메라 오브젝트를 골랐을 때)
//   5. UIPass       백버퍼 UNORM 뷰
// MainPass 는 불투명 드로우 뒤에 스카이박스(전체 화면 삼각형, 깊이 1.0)를 그림.
// 스카이박스는 프레임 셋 t9, IBL(확산 조도·반사 프리필터·BRDF LUT)은 t10~t12 에 꽂힘.
// 재질은 PBR(metallic-roughness)이고 재질 셋이 t0~t6, t16~t20, t33~t37 을 씀.
// 그림자 맵은 "DSV 로 쓰고 → SRV 로 읽는" 첫 리소스라 양쪽에 Barrier 호출이 있음
// (D3D11 에서는 상태 추적만 함).
class Renderer
{
public:
	struct Stats
	{
		uint32_t draws = 0;
		uint32_t shadowDraws = 0;
		uint32_t triangles = 0;   // 메인 패스 삼각형 수
		uint32_t pipelineSwitches = 0;
		uint32_t resourceSetSwitches = 0;
		uint32_t meshSwitches = 0;
		uint32_t renderPasses = 0;
		uint32_t barriers = 0;
		uint32_t events = 0;             // 디버그 마커 수 (CommandList::BeginEvent, 렌더 패스 마커 포함). renderPasses 와 같이 지난 프레임 값
		uint32_t shaderReloads = 0;      // 누적
		uint32_t shadowViews = 0;        // 이번 프레임에 그린 그림자 뷰(아틀라스 타일) 수
		uint32_t shadowCulled = 0;       // 그 뷰의 절두체나 지역광 범위 밖이라 그림자 패스에서 건너뛴 (뷰, 드로우) 쌍 수
		uint32_t culled = 0;             // 카메라 절두체 밖이라 메인·미리보기 패스에서 건너뛴 드로우 수
		uint32_t outlineDraws = 0;       // 선택 외곽선 패스의 드로우 수 (찍기 + 외곽선, 서브메시 단위)
		// 인스턴싱. draws·shadowDraws 는 드로우 호출 수라 배치 하나 = 1. 아래는 배치 수와 배치로 그린 항목 수 —
		// 카메라 뷰(G-buffer·포워드·미리보기)와 깊이 전용 뷰(그림자 타일·캐스케이드·비 차폐 맵)를 따로 셈.
		uint32_t instancedBatches = 0;
		uint32_t instancedItems = 0;
		uint32_t instancedDepthBatches = 0;
		uint32_t instancedDepthItems = 0;
		// GPU 컬링 (4단계, 메인 뷰).
		// 배치·후보 수는 이번 프레임, 보인 수는 리드백이라 몇 프레임 전 값 (--verify-gpu-culling 일 때만).
		// GPU 경로의 항목은 CPU 가 컬링하지 않으므로 culled·instancedItems·triangles 에 들어가지 않음.
		uint32_t gpuCullBatches = 0;     // 컴퓨트가 컬링한 배치 수 (간접 드로우 하나씩)
		uint32_t gpuCullCandidates = 0;  // 그 배치에 든 항목 수 (컬링 전)
		uint32_t gpuCullDraws = 0;       // 간접 드로우 호출 수 (G-buffer·포워드 합. draws 에도 들어감)
		uint32_t gpuCullVisible = 0;     // 리드백: GPU 가 보인다고 센 수 (InstanceCount 합)
		uint32_t gpuCullExpected = 0;    // 리드백과 같은 프레임의 CPU 컬링 수
		// 가림 컬링 (메인 뷰 G-buffer). 앞·뒤 패스에서 그린 수는 몇 프레임 전 값 (리드백). triangles 에는 그 값으로 더함.
		uint32_t occlusionBatches = 0;
		uint32_t occlusionCandidates = 0;   // 절두체 안 후보 수
		uint32_t occlusionEarly = 0;
		uint32_t occlusionLate = 0;         // 후보 − 앞 − 뒤 = 가려져서 그리지 않은 수
		uint32_t lodFarItems = 0;        // 메시 LOD: 카메라 뷰(G-buffer·포워드·미리보기)에서 먼 메시로 그린 항목 수 (경계 구간 포함, 컬링 통과분, 패스마다 셈)
		uint32_t lodFadeItems = 0;       // 그중 경계 구간이라 가까운 메시와 함께 디더로 그린 먼 항목 수 (가까운 쪽도 같은 수만큼 더 그림)
		uint32_t drawItems = 0;          // 이번 프레임 드로우 목록 크기 (서브메시 단위, 컬링 전). draws·culled 는 미리보기 뷰와 풀스크린·파티클·UI 드로우까지 세므로 draws + culled 와 같지 않음
		uint32_t particleEmitters = 0;   // 이번 프레임에 시뮬레이션한 이미터 수
		uint32_t particleEmittersIdle = 0;   // 입자가 없어 이번 프레임에 건너뛴 이미터 수 (RenderSettings::particleIdleSkip)
		uint32_t particleCapacity = 0;   // 그 이미터들의 버퍼 원소 합 (용량. 그리는 쿼드는 간접 드로우라 생존 수만큼)
		uint32_t trails = 0;            // 이번 프레임에 그린 궤적 수 (단면이 둘 이상인 TrailRenderer)
		uint32_t trailSections = 0;     // 그 궤적들의 단면 합 (보간한 뒤. 구간 = 단면 − 궤적 수)
		uint32_t lightning = 0;         // 이번 프레임에 그린 번개 수 (곡선 값 > 0)
		uint32_t lightningPoints = 0;   // 그 번개들의 점 합 (본줄기 + 가지)
		uint32_t lightningLights = 0;   // 덧붙인 임시 점광원 수 (2단계)
		float lightningFlash = 0.0f;    // 전역 번쩍임 값 f (2단계, 0 = 없음)
		uint32_t particlesSpawned = 0;   // 이번 프레임에 생성을 요청한 수 (spawnCount 합. 사망 목록이 모자라면 실제로는 덜 태어남)
		// ---- 비 (docs/features/rain/rain-plan.html) ----
		bool rainActive = false;            // 이번 프레임에 Rain 이 있음
		uint32_t rainDrops = 0;             // 그린 빗방울 수 (뷰 하나 기준. 차폐 판정으로 접힌 것 포함)
		uint32_t rainSplashes = 0;          // 그린 튐 물방울 쿼드 수 (뷰 하나 기준, 빗방울이 안 떨어진 칸·거리로 끊긴 물방울 포함)
		uint32_t rainOcclusionDraws = 0;    // 차폐 맵 패스 드로우 수
		uint32_t rainOcclusionCulled = 0;   // 차폐 맵 상자 밖이라 건너뛴 드로우 수
		float rainWetness = 0.0f;           // b0 에 올린 젖음 (보간된 값)
		// ---- 디퍼드·클러스터드·SSAO (메인 뷰 기준) ----
		bool deferredPath = false;         // 이번 프레임 메인 뷰가 디퍼드로 그려졌는가
		uint32_t gbufferDraws = 0;         // G-buffer 패스 드로우 수
		uint32_t forwardOpaqueDraws = 0;   // 디퍼드 프레임에서 포워드로 간 불투명 드로우 수 (CanUseDeferred 가 거른 것)
		uint32_t lightsVisible = 0;        // 3a: 메인 카메라 절두체에 경계 구가 걸친 지역광 수 (방향광 제외)
		uint32_t lightsCulled = 0;         // 3a: 절두체 밖이라 그림자·클러스터에서 뺀 지역광 수
		uint32_t clusterLightRefs = 0;     // 클러스터 목록에 들어간 (클러스터, 조명) 쌍 수 = t31 원소 수
		uint32_t clusterMaxLights = 0;     // 한 클러스터의 최대 조명 수
		uint32_t clusterOverflow = 0;      // t31 용량이 모자라 버린 쌍 수 (0 이어야 함)
		// GPU 비닝이면 위 세 값과 아래 두 값은 몇 프레임 (≥ kFrameCount) 전 메인 뷰의 것
		// (Staging 리드백 — 기다리지 않음)
		uint32_t clusterTileRefs = 0;   // GPU 1단계: 타일 마스크에 켜진 (타일, 조명) 쌍 수
		uint32_t clusterTileMaxLights = 0;
		bool clusterGpu = false;             // 이번 프레임 비닝을 컴퓨트로 했는가
		uint32_t shadowViewsOffscreen = 0;   // 메인 카메라 절두체 밖 지역광에 간 그림자 뷰 수 (3a 를 끄면 늘어남 — 낭비된 아틀라스 타일)
		bool ssao = false;                   // 이번 프레임 메인 뷰에 SSAO 를 그렸는가
		bool sss = false;                    // 이번 프레임 메인 뷰에 피부 SSS 를 그렸는가
		uint32_t sssRectPixels = 0;          // 메인 뷰 SSS 블러가 돈 사각형 넓이 (픽셀, stage5-plan 3.6). 화면 전체면 뷰 크기
		// ---- 피사계 심도 (메인 뷰, docs/features/dof/dof-plan.html) ----
		bool dof = false;                    // 이번 프레임 메인 뷰에 DOF 를 돌렸는가
		float dofFocusTarget = 0.0f;         // CPU 가 정한 목표 초점 거리 (m. 화면 점 방식은 GPU 가 정하므로 0)
		float dofFocusGpu = 0.0f;            // 리드백: GPU 초점 버퍼의 지금 초점 거리 S (몇 프레임 전 값)
		float dofFStop = 0.0f;               // 쓴 조리개 값
		float dofFocalLength = 0.0f;         // 렌즈 초점 거리 f (m)
		float dofNearLimit = 0.0f;           // 피사계 심도 앞·뒤 끝 (m, 목표 초점 거리 기준)
		float dofFarLimit = 0.0f;
		float dofHyperfocal = 0.0f;          // 과초점 거리 (m)
		float dofMaxRadius = 0.0f;           // 반경 상한 (전체 해상도 픽셀)
		// ---- 화면 공간 반사 (메인 뷰, docs/features/puddle-water/puddle-water-plan.html) ----
		bool ssr = false;                    // 이번 프레임 메인 뷰에 SSR 을 돌렸는가
		uint32_t ssrSteps = 0;               // 쓴 걸음 수
		float ssrMaxRoughness = 0.0f;        // 쓴 거칠기 상한
		bool rainWaves = false;              // 이번 프레임 웅덩이 파동 텍스처가 유효함 (b0 rainWave.w > 0)
		uint32_t rainWaveSteps = 0;          // 이번 프레임에 돈 파동 걸음 수 (0~4)
		uint32_t rainWaveFeet = 0;           // 이번 프레임 파동 상수버퍼에 올린 발 수 (닿은 발만)
		uint64_t rainWaveStepTotal = 0;      // 마지막 초기화 뒤 지금까지 돈 걸음 수 (이번 프레임 포함). 시간 = 걸음 수 / 60 초
		// ---- 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html) ----
		uint32_t probes = 0;                 // 이번 프레임 b0 에 올린 프로브 수 (찍힌 것만)
		bool probeCaptured = false;          // 이번 프레임에 프로브 하나를 찍었는가
		uint64_t probeCaptureTotal = 0;      // 지금까지 찍은 횟수
		// ---- 디퍼드 데칼 (docs/features/decal/decal-plan.html) ----
		uint32_t decals = 0;                 // 이번 프레임 씬의 켜진 데칼 수
		uint32_t decalsDrawn = 0;            // 메인 뷰에 그린 데칼 수 (절두체 컬링 뒤)
		bool decalSurface = false;           // 메인 뷰가 노멀·거칠기 경로 (복사 + 4 장 패스) 를 탔는가
		uint32_t runtimeDecals = 0;          // 런타임 데칼 풀 (DecalPool) 의 살아 있는 칸 수 (켜진 풀 합, 6단계)
		// ---- 그리기 목록 캐시 (docs/features/draw-list-cache/draw-list-cache-plan.html) ----
		bool drawListReused = false;            // 이번 프레임에 목록을 다시 만들지 않고 자세만 고쳤는가
		uint32_t drawListTouched = 0;           // 그때 다시 계산한 오브젝트 수 (움직인 것 + 컴포넌트·강조·디졸브·스키닝이 있는 것)
		const char* drawListRebuildReason = ""; // 다시 만들었으면 그 이유 (캐시를 끈 경우 "off")
	};

	// 2048² 메인 아틀라스는 지역광(스팟·포인트) 전용: 256² 타일 64개를 8×8 로 배치 (D32 약 16MB).
	// 스팟 = 1타일, 포인트 = 연속 6타일.
	// 방향광(캐스케이드 1~4 모두)은 이 아틀라스가 아니라 아래의 CSM 전용 아틀라스에 그림.
	static constexpr uint32_t kShadowAtlasSize = 2048;
	static constexpr uint32_t kShadowTileSize = 256;   // 지역광 타일
	static constexpr uint32_t kShadowLocalTileCount = 64;
	static constexpr uint32_t kMaxPointShadows = 4;   // 한 프레임에 그림자를 만드는 포인트 수 상한. 하나가 장면을 여섯 번 그려 GPU 비용이 큼 (남는 타일은 스팟이 씀)
	static constexpr uint32_t kShadowPcfBorder = 3;   // PCF 5×5 반경 2 + 쌍선형 1 (텍셀)

	// 방향광 전용 아틀라스. 캐스케이드 2~4개면 아래 그림처럼 1024² 칸 네 개, 단일 뷰(캐스케이드 1)면 2048²
	// 전체를 한 뷰가 씀.
	//   ┌─────────┬─────────┐
	//   │ C0      │ C1      │   캐스케이드 네 장 모두 1024²
	//   │ 1024²   │ 1024²   │
	//   ├─────────┼─────────┤
	//   │ C2      │ C3      │
	//   │ 1024²   │ 1024²   │
	//   └─────────┴─────────┘   2048² (D32 약 16MB)
	// 균등 해상도: 분할(practical split)이 "캐스케이드마다 해상도가 같다"는 전제로 화면 픽셀당 텍셀 밀도를 맞추기 때문.
	// 해상도를 바꾸려면 kCsmCascadeSize 와 CsmRect(RendererShadow.cpp)의 배치를 같이 고칠 것.
	static constexpr uint32_t kCsmAtlasWidth = 2048;
	static constexpr uint32_t kCsmAtlasHeight = 2048;
	static constexpr uint32_t kCsmCascadeSize[4] = { 1024, 1024, 1024, 1024 };

	// 그림자 뷰 하나 = 아틀라스의 사각형 하나 + 그 사각형에 그릴 광원 행렬.
	// 조명마다 0개 이상 (방향광 1, 스팟 1, 포인트 6, 캐스케이드 N).
	struct ShadowView
	{
		DirectX::XMFLOAT4X4 viewProj;        // 행우선 (올릴 때 전치)
		uint32_t x = 0, y = 0, size = 0;     // 아틀라스 안의 픽셀 사각형 (정사각형)
		uint32_t atlas = 0;                  // 0 = 메인 아틀라스(m_shadowMap), 1 = CSM 아틀라스(m_csmMap)
		DirectX::XMFLOAT4 params = {};       // b6 의 params 와 같은 뜻
		DirectX::XMFLOAT2 depthRange = {};   // b6 의 depthRange (near, far)
		DirectX::XMFLOAT4 cullSphere = {};   // 단계 6. xyz = 광원 위치, w = 범위. w = 0 이면 구 검사 없이 절두체로만 컬링
		uint32_t lightIndex = 0;             // 씬 조명 번호 (Scene::GetLights 의 인덱스. BuildShadowViews 끝에서 t15 번호를 이 번호로 바꿔 둠)
	};
	uint32_t GetShadowViewCount() const { return m_shadowViewCount; }
	const ShadowView& GetShadowView(uint32_t index) const { return m_shadowViews[index]; }
	uint32_t GetSkippedShadowLights() const { return m_skippedShadowLights; }
	uint32_t GetUsedLocalTiles() const { return m_usedLocalTiles; }

	// ---- 디버그: 컬링 카메라 고정 (docs/features/freeze-culling-camera/freeze-culling-camera-plan.html) ----
	// 켜면 그 순간 camera 의 위치·방향·렌즈를 사본으로 잡고, 켜 둔 항목을 그 사본 기준으로 계산함.
	// 에디터 카메라를 자유롭게 옮겨서 "고정된 시점에서 무엇이 버려졌는지"를 바깥에서 볼 수 있음.
	// 그리는 일(b0·클러스터 상자·반투명 정렬·TAA·파티클)은 늘 지금 카메라를 씀.
	// 끄면 다시 매 프레임 현재 카메라를 따라감.
	// Render 는 한 프레임에 여러 번 불려 안에서 잡으면 미리보기 카메라가 잡힐 수 있으므로 카메라는 호출자가 직접 넘김.
	// 런타임 디버그 상태일 뿐이라 씬 파일에는 저장하지 않음.
	struct CullFreezeParts
	{
		bool cascades = true;   // BuildShadowViews 의 캐스케이드 분할·광원 뷰 (프레임 공용 — 미리보기 그림자에도 걸림)
		bool objects = true;    // DrawItems 의 오브젝트 절두체 컬링 (메인 뷰만)
		bool lights = true;     // CullLights 의 절두체·그림자 점수 + 컬링된 지역광을 클러스터에서 뺌 (프레임 공용, 클러스터드일 때만 빛이 꺼짐)
	};
	void SetCullFreeze(bool freeze, const Camera& camera, CullFreezeParts parts = {});
	void SetCullFreezeParts(CullFreezeParts parts) { m_cullFreezeParts = parts; }   // 고정 중 항목만 바꿈 (카메라 사본은 그대로)
	bool IsCullFrozen() const { return m_cullFrozen; }
	CullFreezeParts GetCullFreezeParts() const { return m_cullFreezeParts; }
	const Camera& GetCullFreezeCamera() const { return m_cullFreezeCamera; }   // 오버레이용 (고정 중일 때만 의미 있음)
	bool IsCascadeFrozen() const { return m_cullFrozen && m_cullFreezeParts.cascades; }
	// 고정 시점에서 절두체 밖이라 컬링된 지역광인가 (씬 조명 번호).
	// 고정 중이고 lights 항목이 켜져 있을 때만 true 가 나옴.
	bool IsLightCulledByFreeze(uint32_t sceneLightIndex) const;
	// 이번 프레임의 캐스케이드별 절두체 조각 꼭짓점 8개:
	// [0..3] 앞면 (−x−y, +x−y, −x+y, +x+y), [4..7] 뒷면 같은 순서. 월드 좌표.
	// GetCascadeFrustumCount() 가 0 이면 이번 프레임에 CSM 을 안 쓴 것.
	uint32_t GetCascadeFrustumCount() const { return m_cascadeCount; }
	const DirectX::XMFLOAT3* GetCascadeFrustumCorners(uint32_t cascade) const { return m_cascadeCorners[cascade]; }

	Renderer();
	~Renderer();

	bool Initialize(RHI::Device* device);
	void Shutdown();

	// 그림자 패스 + 메인 패스. 프레임의 UI 패스에서는 아래 두 함수 사이에 ImGui 를 그림.
	void Render(const Scene& scene, const Camera& camera, float totalTime, const DebugDraw& debugDraw);
	void BeginUIPass();   // 백버퍼 UNORM 뷰, 깊이 없음, 게임은 Load (씬 위에 그림), 에디터는 Clear
	void EndUIPass();     // 패스 종료 + 백버퍼 RenderTarget → Present 전이

	// 셰이더를 소스에서 다시 컴파일하고 PSO 캐시를 비움. 실패하면 이전 셰이더를 유지함.
	// Debug 빌드에서는 소스 파일 수정 시각을 감시해 자동으로 호출함. 수동 호출도 가능(F4).
	bool ReloadShaders();

	RenderSettings& GetSettings() { return m_settings; }
	const RenderSettings& GetSettings() const { return m_settings; }
	const Stats& GetStats() const { return m_stats; }
	// 웅덩이 파동의 발 (지난 PrepareRainWaves 가 본 것 — WaterInteractor 의 발과 시험용 발).
	// 에디터가 디버그 뷰 25 에서 원으로 그림
	struct WaveFootDebug
	{
		DirectX::XMFLOAT3 position = {};
		float radius = 0.0f;
		bool contact = false;   // 바닥에 닿음 (파동을 누름)
	};
	const std::vector<WaveFootDebug>& GetWaveFeetDebug() const { return m_waveFeetDebug; }
	size_t GetPipelineCount() const;
	size_t GetGpuMeshCount() const { return m_gpuMeshes.size(); }
	size_t GetGpuMaterialCount() const { return m_gpuMaterials.size(); }
	size_t GetTextureCount() const { return m_textures.GetCount(); }
	void ReloadTexture(const std::string& name) { m_textures.Evict(name); }   // 임포트 설정을 바꾼 텍스처를 다음 프레임에 다시 읽게 함
	TextureHandle GetShadowMap() const { return m_shadowMap; }                // 디버그 표시용
	TextureHandle GetCsmMap() const { return m_csmMap; }                      // 디버그 표시용 (CSM 전용 아틀라스)

	// 씬 뷰를 오프스크린 텍스처에 그림 (에디터용). 0×0 이면 백버퍼에 직접 그림 (기존 동작).
	// 크기가 바뀌면 텍스처를 다시 만듦.
	// 색 텍스처는 UNORM(TYPELESS) — sRGB 뷰로 그리고 ImGui 는 UNORM SRV 로 읽음.
	void SetSceneTarget(uint32_t width, uint32_t height);
	// HDR: 게임 모드(백버퍼에 직접 그릴 때)의 출력 크기. Engine 이 초기화·리사이즈 때 알려 줌.
	// 값만 저장하고 텍스처는 Render 가 만듦 (EnsureGameTarget, HDR·깊이는 이 크기 × TSR 렌더 배율).
	void SetOutputSize(uint32_t width, uint32_t height);
	bool IsOffscreen() const { return m_mainView.color.IsValid(); }
	TextureHandle GetSceneTexture() const { return m_mainView.color; }
	uint32_t GetSceneWidth() const { return m_sceneWidth; }
	uint32_t GetSceneHeight() const { return m_sceneHeight; }

	// 카메라 미리보기. 에디터가 선택한 카메라 오브젝트의 시점으로 메인 패스를 한 번 더
	// (같은 그림자 맵, 같은 드로우 목록으로) 작은 텍스처에 그림.
	// 카메라 포인터는 Render 가 끝날 때까지 유효해야 함. nullptr 이거나 0×0 이면 그리지 않음.
	void SetPreviewTarget(uint32_t width, uint32_t height);
	// SetFrameDeltaTime: 이번 프레임의 dt (초) — 장면을 움직인 것과 같은 값
	// (Engine::Render 가 Time::GetDeltaTime 을 넘김, 시간 배율 전).
	// 모션 블러가 길이를 기준 fps 에 맞출 때 씀 (PostProcessSettings::motionBlurTargetFps).
	// SetPreviewCamera: sourceId 는 이 카메라를 만든 오브젝트 (GameObject::GetId).
	// 에디터는 늘 같은 Camera 사본을 넘기므로 포인터로는 대상이 바뀐 것을 알 수 없음 —
	// id 가 바뀌면 미리보기 뷰의 지난 프레임(속도·TAA 히스토리)을 버림.
	void SetFrameDeltaTime(float seconds) { m_frameDeltaTime = seconds; }
	void SetPreviewCamera(const Camera* camera, uint64_t sourceId = 0)
	{
		m_previewCamera = camera;
		m_previewSourceId = sourceId;
	}
	TextureHandle GetPreviewTexture() const { return m_previewView.color; }
	// 선택 외곽선 (docs/features/rhi-features/rhi-features-plan.html 2단계).
	// ids = GameObject::GetId, 자식까지 함께 그림. 비우면 외곽선 패스를 열지 않음.
	// 에디터가 프레임마다 선택을 넘김 (편집 모드만). 메인 뷰에만 그림.
	void SetOutlineObjects(const std::vector<uint64_t>& ids) { m_outlineIds = ids; }
	// 이번 프레임에 미리보기를 그릴 수 있는 상태면 그 크기를 돌려줌 (Render 의 previewActive 와 같은 조건).
	// UI 시스템이 미리보기용 레이아웃을 만들 때 씀.
	bool GetPreviewSize(uint32_t& width, uint32_t& height) const;
	// 메인 뷰 출력 크기 (에디터 = 씬 창, 게임 = 백버퍼)
	uint32_t GetMainViewWidth() const;
	uint32_t GetMainViewHeight() const;
	// 메인 뷰를 실제로 그리는 크기 (TSR 렌더 배율 적용)
	uint32_t GetMainRenderWidth() const { return m_mainView.width; }
	uint32_t GetMainRenderHeight() const { return m_mainView.height; }
	const Camera* GetPreviewCamera() const { return m_previewCamera; }
	// UI 텍스처의 픽셀 크기 (9-slice·preserveAspect·레이아웃).
	// 처음 물으면 읽어 둠 (UI 가 그릴 때와 같은 선형 색공간). 실패면 false
	bool GetUITextureSize(const std::string& name, const Scene& scene, uint32_t& width, uint32_t& height);
	// UI 텍스처를 미리 읽어 둠 (UISystem::PreloadTextures).
	// '/' 로 끝나는 이름은 Assets/Textures 기준 폴더 — 하위 폴더까지 모두.
	void PreloadUITextures(const std::vector<std::string>& names, const Scene& scene);

	// 게임 UI (docs/features/ui-canvas/ui-canvas-plan.html).
	// UISystem::Build 가 만든 그리기 목록을 Render 전에 넘김 — Render 안에서 올리고 톤 패스 뒤에 그림.
	// 목록은 Render 가 끝날 때까지 살아 있어야 함. nullptr 이거나 비어 있으면 UI 패스 없음.
	void SetUIDrawList(const UIDrawList* list) { m_uiDrawList = list; }

	// 후처리 단계별 썸네일 (에디터의 "Post Stages" 창).
	// 창이 열려 있는 동안 매 프레임 RequestPostCapture 를 부르면
	// 다음 Render 가 단계마다 HDR 결과를 톤매핑한 작은 텍스처에 그림.
	// 요청이 없으면 비용이 없음. 메인 카메라, 에디터(오프스크린) 전용.
	// 꺼져서 그리지 않은 단계는 active = false 임. 단계 0~5 는 색 효과를 뺀 그림임.
	//   0  Scene (후처리 전)
	//   1  TAA
	//   2  DOF
	//   3  Motion
	//   4  Blur
	//   5  Bloom
	//   6  Final (후처리 + 색 효과)
	static constexpr uint32_t kPostStageCount = 7;   // Scene, TAA, DOF, Motion, Blur, Bloom, Final
	struct PostStageThumb
	{
		TextureHandle texture;
		const char* name = "";
		bool active = false;   // 이번 프레임에 그려졌는가
	};
	void RequestPostCapture();   // 썸네일 텍스처를 (필요하면) 만듦 — UI 를 만드는 중에 불러야 함. 이번 프레임의 UI 가 그 텍스처 ID 를 씀
	const PostStageThumb& GetPostStage(uint32_t index) const { return m_stageThumbs[index]; }
	uint32_t GetPostStageWidth() const { return m_thumbWidth; }
	uint32_t GetPostStageHeight() const { return m_thumbHeight; }

	// 메시/재질이 파괴되거나 내용이 바뀌면 캐시 항목을 버림.
	void InvalidateMesh(const Mesh* mesh);
	void InvalidateMaterial(const Material* material);
	// 씬의 모든 메시·재질 캐시를 버림 (Scene::Clear 전에 호출).
	// releaseTextures 가 true 면 내장이 아닌 텍스처도 버림.
	void InvalidateScene(const Scene& scene, bool releaseTextures);
	// 속도 버퍼·TAA 의 "지난 프레임"을 모두 버림:
	// 뷰마다 지난 카메라 행렬·TAA 히스토리, 오브젝트마다 지난 World·팔레트.
	// 씬 불러오기·새 씬·재생 시작/정지처럼 화면이 끊기는 곳에서 부름 —
	// 안 부르면 한 프레임 동안 큰 속도·이전 화면이 남음.
	void ResetTemporalHistory();

private:
	struct GpuMesh
	{
		BufferHandle vertexBuffer;
		BufferHandle indexBuffer;
		uint32_t indexCount = 0;
		Format indexFormat = Format::R32_UINT;   // 정점 65,536개 미만이면 R16_UINT
		VertexFormat vertexFormat = VertexFormat::PositionColorNormalTexcoordTangent;
		// 메시 LOD: BuildDrawList 가 프레임 처음에 씬의 MeshLod 를 여기 적어 둠
		// (lodStamp == m_lodStamp 일 때만 유효).
		// 오브젝트마다 연결 표를 찾지 않고 이미 구한 GpuMesh 에서 바로 읽으려는 것임.
		// 거리는 카메라 ↔ 오브젝트 경계 구 중심임.
		// [lodStart, lodEnd) 가 크로스페이드 구간이며(크로스페이드를 끄면 둘 다 farDistance),
		// 바로 바꿀 때의 기준은 lodSwitchSq 임.
		const Mesh* lodFarMesh = nullptr;
		const GpuMesh* lodFarGpu = nullptr;
		float lodStartSq = 0.0f;
		float lodEndSq = 0.0f;
		float lodSwitchSq = 0.0f;
		float lodStart = 0.0f;
		float lodInvBand = 0.0f;
		uint64_t lodStamp = 0;
	};

	// Material = 상수버퍼 + ResourceSet(b3, t0, t1, s0). PSO는 Desc가 캐시 키이므로
	// 여기 저장하지 않고 매 프레임 GetPipelineFor로 얻음(핫리로드로 캐시가 비워져도 안전함).
	// 셋에 들어간 텍스처·샘플러가 재질 편집으로 바뀌면 셋을 다시 만듦.
	struct GpuMaterial
	{
		BufferHandle constants;
		ResourceSetHandle set;
		TextureHandle boundAlbedo;
		TextureHandle boundNormal;
		TextureHandle boundMetallicRoughness;   // PBR
		TextureHandle boundOcclusion;
		TextureHandle boundEmissive;
		TextureHandle boundSpecular;   // KHR_materials_specular
		TextureHandle boundSpecularColor;
		TextureHandle boundClearcoat;   // KHR_materials_clearcoat
		TextureHandle boundClearcoatRoughness;
		TextureHandle boundClearcoatNormal;
		TextureHandle boundTransmission;   // KHR_materials_transmission
		TextureHandle boundDissolveNoise;  // t20 디졸브 노이즈 (비면 builtin:noise)
		TextureHandle boundDetailNormal;   // t33~t37 캐릭터 재질 (docs/features/character-materials/character-materials-plan.html)
		TextureHandle boundDetailMask;
		TextureHandle boundHeight;
		TextureHandle boundHairDirection;
		TextureHandle boundSubsurface;
		SamplerHandle boundSampler;
		uint64_t uploadedFrame = UINT64_MAX;   // 이번 프레임에 셋 검사와 상수 업로드를 마쳤는지 (같은 프레임의 다음 호출은 바로 돌려줌)
		uint64_t cacheBuild = 0;               // 그리기 목록 캐시: 이 재질을 마지막으로 재질 목록에 넣은 RebuildDrawList 번호 (중복 없이 한 번만)

		// 셋을 만들 때 본 입력의 사본. 프레임마다 이것과 재질을 비교해, 같으면 텍스처 이름 → 핸들 조회를
		// 통째로 건너뜀 (바뀌는 것은 재질 편집·샘플러 덮어쓰기·텍스처 캐시 비우기뿐).
		std::string albedoName, normalName, metallicRoughnessName, occlusionName, emissiveName, specularName, specularColorName, clearcoatName, clearcoatRoughnessName, clearcoatNormalName, transmissionName, dissolveNoiseName, detailNormalName, detailMaskName, heightName, hairDirectionName, subsurfaceName;
		bool albedoSrgb = true;
		SamplerHandle sampler;
		uint64_t textureGeneration = UINT64_MAX;   // 셋을 만들 때의 TextureCache::GetGeneration()
	};

	// 이번 프레임에 그릴 오브젝트 하나의 계산 결과. 월드 행렬(부모 계층 곱)·역행렬·경계 구를 프레임에 한 번만
	// 구해 두고, 그림자 뷰 여러 개 + 메인 + 미리보기 패스의 모든 드로우가 이것을 다시 씀.
	struct ObjectData
	{
		DirectX::XMFLOAT4X4 world;                                       // 전치해서 저장 (b1 에 그대로 올림)
		DirectX::XMFLOAT4X4 worldInvTranspose;                           // 올리는 값은 W⁻¹ (ShaderConstants.h)
		DirectX::XMFLOAT4 sphere;                                        // 월드 경계 구 (xyz = 중심, w = 반지름). 컬링용
		const std::vector<DirectX::XMFLOAT4X4>* skinPalette = nullptr;   // 스키닝 오브젝트의 조인트 팔레트 (씬이 소유, 이번 프레임 동안 유효). 비면 단위행렬
		bool skinned = false;                                            // 스키닝 메시면 드로우마다 b7 에 팔레트를 올림
		// 속도 버퍼: 지난 프레임 World (전치, b1 prevWorld). 지난 프레임에 없던 오브젝트면 world 와 같음.
		DirectX::XMFLOAT4X4 prevWorld;
		// 지난 프레임 팔레트의 위치 (m_motionPalettes[지난] 안).
		// 없으면 prevPaletteCount = 0 → 이번 팔레트를 b13 에도 올림.
		uint32_t prevPaletteOffset = 0;
		uint32_t prevPaletteCount = 0;
		// 오브젝트별 강조 (b1 의 highlight*, Scene/Highlight.h). 자기나 조상의 Highlight 에서 옴. 없으면 0 (강조 없음).
		DirectX::XMFLOAT4 highlightTint = {};
		DirectX::XMFLOAT4 highlightFlash = {};
		DirectX::XMFLOAT4 highlightRim = {};
		// 디졸브 (b1 의 dissolveEdge: rgb 경계 빛, a 진행도. 경계 폭은 highlightFlash.w).
		// 자기나 조상의 Dissolve 에서 옴. 없으면 0.
		DirectX::XMFLOAT4 dissolveEdge = {};
		// 선택 외곽선 대상 (SetOutlineObjects 의 id 가 자기나 조상).
		// RenderOutlinePass 가 이 오브젝트의 드로우를 다시 그림.
		bool outlined = false;
	};
	// 뷰 하나의 "지난 프레임" (ViewTarget::temporal). 메인과 미리보기는 서로 다른 카메라라 따로 가짐.
	struct TemporalState
	{
		DirectX::XMFLOAT4X4 prevUnjitteredViewProj;   // 전치 (b0 그대로). hasPrev 가 거짓이면 의미 없음
		const Camera* lastCamera = nullptr;           // 지난 프레임에 이 뷰를 그린 카메라. 바뀌면 (미리보기 대상·재생 전환) 리셋
		uint32_t frameIndex = 0;                      // 이 뷰를 그린 프레임 수 (TAA 지터 위상)
		bool hasPrev = false;
		bool historyValid = false;   // TAA 히스토리에 쓸 만한 지난 결과가 있음
		uint32_t current = 0;        // TAA: 이번 프레임이 쓸 히스토리 (0/1)
	};
	// 뷰 하나의 피사계 심도 값 (ViewTarget::dof).
	// PrepareDof 가 프레임마다 그 뷰의 카메라로 채우고 RenderDof 가 b4 로 올림.
	// 배열 네 칸 = DofConstants 의 lens·focus·mode·size (ShaderConstants.h — 이 헤더는 그 파일을 include 하지 않음).
	struct DofViewState
	{
		bool active = false;     // 이번 프레임 이 뷰에 DOF 를 돌림 (설정 켬 + 원근 카메라 + 디버그 뷰 0·23 + PSO·타깃)
		bool ranLast = false;    // 지난 프레임에 돌았음. 아니면 이번 프레임은 초점을 바로 목표로 (리셋)
		bool reset = true;       // 초점 버퍼 값을 믿을 수 없음 (처음·ResetTemporalHistory·타깃을 다시 만듦)
		const Camera* lastCamera = nullptr;   // 지난 프레임의 카메라. 바뀌면 (미리보기 대상·재생 전환) 리셋
		bool mainView = false;   // 메인 뷰 (초점 버퍼를 리드백함)
		float lens[4] = {};
		float focus[4] = {};
		float mode[4] = {};
		float size[4] = {};
		// 패널·통계용 (CPU 값, 수동·오브젝트 방식이면 목표 초점 거리 기준)
		float fStop = 0.0f;          // 쓴 조리개 값 (오브젝트에 맞추기면 맞춘 값)
		float focalLength = 0.0f;    // f (m)
		float hyperfocal = 0.0f;     // H (m)
		float nearLimit = 0.0f;      // 피사계 심도 앞 끝 (m)
		float farLimit = 0.0f;       // 뒤 끝 (m, 무한이면 FLT_MAX)
	};

	struct DrawItem
	{
		PipelineHandle pipeline;          // 메인 패스 PSO (정렬 키)
		PipelineHandle shadowPipeline;    // 그림자 패스 PSO. unlit 재질은 빈 핸들 (그림자를 만들지 않음)
		PipelineHandle occluderPipeline;  // 비 차폐 맵 PSO (그림자 PSO 의 바이어스 없는 변형). 비가 없는 프레임·그림자를 만들지 않는 항목은 빈 핸들
		bool shadowAlpha = false;         // 그림자가 알파 테스트 변형 (컷아웃 재질 또는 디졸브 중) — 그림자 패스가 재질 셋도 묶음
		const Material* material;         // 정렬 키
		const Mesh* mesh;                 // 정렬 키
		const GpuMaterial* gpuMaterial;   // BuildDrawList 가 만들어 둠 (드로우 루프에서는 생성하지 않음)
		const GpuMesh* gpuMesh;
		PipelineHandle gbufferPipeline;   // G-buffer 패스 PSO. deferred 가 거짓이면 빈 핸들
		bool deferred = false;            // G-buffer 에 담을 수 있는 재질 (CanUseDeferred). 디퍼드 프레임에서 포워드 대신 G-buffer 패스로 감
		bool blended = false;             // 알파 블렌드·투과 재질. 불투명·하늘 뒤에 먼 것부터 따로 그림 (정렬 키의 맨 앞)
		uint32_t object = 0;              // m_objects 인덱스
		uint32_t indexStart = 0;          // 서브메시 범위
		uint32_t indexCount = 0;
		// 인스턴싱 (3단계): 배치에 넣을 수 있는 항목 — 불투명, 스키닝·바다·머리카락 아님, 강조·디졸브 없음.
		// 인스턴스 PSO 는 배치가 실제로 생길 때 GetPipelineFor(…, instanced) 로 얻으므로
		// 키에 필요한 미러 여부를 들고 다님.
		bool instanceable = false;
		bool mirrored = false;
		// 메시 LOD (m_drawList 의 항목만): lod 면 거리 기준은 gpuMesh 의 lod* 칸이고,
		// 이 오브젝트의 먼 메시 항목은 m_farItems 의 [farFirst, farFirst + farCount).
		// 서브메시가 여럿인 오브젝트는 먼 항목을 한 번만 내도록 첫 항목에만 lodLead.
		uint32_t farFirst = 0;
		uint16_t farCount = 0;
		bool lod = false;
		bool lodLead = false;
		bool lodFade = false;   // 경계 구간에서 크로스페이드할 수 있음 (이 오브젝트의 가까운·먼 항목이 모두 배치에 들 수 있음)
		uint8_t lodFarPasses = 0;   // 먼 항목이 들어가는 패스 비트 (1 = G-buffer, 2 = 포워드·블렌딩). 몫이 없는 패스는 거리를 보지 않음
	};
	// 인스턴싱의 배치 하나: 보이는 항목 목록(m_visibleScratch)의 [first, first + count).
	// count 가 1 이면 일반 드로우,
	// 2 이상이면 인스턴스 스트림의 [streamStart, streamStart + count) 에 오브젝트 번호가 있음.
	struct InstanceRun
	{
		uint32_t first = 0;
		uint32_t count = 1;
		uint32_t streamStart = 0;
		bool fade = false;   // 메시 LOD 크로스페이드 배치 — 개수가 1 이어도 스트림으로 그림 (진행도가 스트림 번호의 위 비트에 있음)
	};

	// 뷰 하나(메인 씬 뷰, 카메라 미리보기)가 그리는 데 필요한 텍스처 묶음. 메인과 미리보기가 같은 함수로
	// 만들어지고 그려짐. G-buffer·SSAO 텍스처를 추가할 때 여기에 넣으면 두 뷰가 함께 받음.
	struct PostScratch;
	struct ViewTarget;

	// ---- 셰이더·레이아웃·패스 표 (Renderer.cpp 의 kShaders, kPasses) ----
	// 셰이더를 추가할 때: ShaderId 에 한 줄, kShaders 에 한 줄. 로드·핫리로드 감시·검증·해제는 표를 돌며 함.
	enum ShaderId : uint32_t
	{
		Shader_BasicVS,
		Shader_BasicPS,
		Shader_ShadowVS,
		Shader_SkyVS,
		Shader_SkyPS,
		Shader_ScreenVS,
		Shader_TonemapPS,
		Shader_PostPS,
		Shader_BasicSkinVS,
		Shader_ShadowSkinVS,
		Shader_DebugLineVS,
		Shader_DebugLinePS,
		Shader_BlurCS,
		Shader_BlurWeightsCS,
		Shader_ParticleResetCS,
		Shader_ParticleSimCS,
		Shader_ParticleArgsCS,
		Shader_ParticleEmitCS,
		Shader_ParticleSortInitCS,
		Shader_ParticleSortStepCS,
		Shader_ParticleVS,
		Shader_ParticlePS,
		Shader_GBufferPS,
		Shader_DeferredLightPS,
		Shader_SsaoPS,
		Shader_SsaoBlurPS,
		Shader_VelocityDebugPS,
		Shader_MotionBlurPS,
		Shader_TaaPS,
		Shader_ClusterViewCS,
		Shader_ClusterTileCS,
		Shader_ClusterCountCS,
		Shader_ClusterScanCS,
		Shader_ClusterFillCS,
		Shader_OceanVS,
		Shader_OceanPS,
		Shader_OceanGBufferPS,
		Shader_UIVS,
		Shader_UIPS,
		Shader_ShadowAlphaVS,       // 알파 테스트 그림자 (컷아웃·디졸브, Shaders/ShadowAlpha.hlsli)
		Shader_ShadowAlphaSkinVS,
		Shader_ShadowAlphaPS,
		Shader_RainVS,              // 비 (docs/features/rain/rain-plan.html, Shaders/Rain.hlsli)
		Shader_RainPS,
		Shader_RainSplashVS,
		Shader_RainSplashPS,
		Shader_OutlineVS,           // 선택 외곽선 (docs/features/rhi-features/rhi-features-plan.html 2단계, Shaders/Outline.hlsli)
		Shader_OutlineSkinVS,
		Shader_OutlinePS,
		Shader_BasicInstancedVS,         // 인스턴싱 (3단계): BasicVS 에 INSTANCED — 행렬을 t21 에서 인스턴스 번호로 읽음
		Shader_ShadowInstancedVS,
		Shader_ShadowAlphaInstancedVS,
		Shader_InstanceCullResetCS,      // GPU 컬링 (4단계, Shaders/InstanceCull.hlsli)
		Shader_InstanceCullCS,
		Shader_OcclusionResetCS,         // 가림 컬링 (Shaders/Occlusion.hlsli)
		Shader_OcclusionEarlyCS,
		Shader_OcclusionLateCS,
		Shader_HiZBuildCS,
		Shader_BasicLodFadeVS,           // 메시 LOD 크로스페이드 (docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html 2단계, Shaders/LodFade.hlsli)
		Shader_BasicLodFadePS,
		Shader_GBufferLodFadePS,
		Shader_TrailVS,                  // 검 궤적 (docs/features/sword-trail/sword-trail-plan.html, Shaders/Trail.hlsli)
		Shader_TrailPS,
		Shader_LightningVS,              // 낙뢰 (docs/features/lightning/lightning-plan.html, Shaders/Lightning.hlsli)
		Shader_LightningPS,
		Shader_HairPS,                   // 머리카락 (docs/features/character-materials/character-materials-plan.html, Shaders/Hair.hlsli): BasicPS 에 SHERLOCK_HAIR
		Shader_DeferredLightSssPS,       // 피부 SSS (같은 계획 4.6·4.7): 디퍼드 라이팅에 SHERLOCK_SSS_SPLIT — 출력 둘 (hdr, sssDiffuse)
		Shader_SssBlurPS,                // 분리형 블러 (가로·세로)
		// 머리카락 디퍼드 (docs/features/character-materials/character-materials-stage5-plan.html 3.7):
		// 라이팅에 SHERLOCK_HAIR_DEFERRED — 일반·SSS 두 변형
		Shader_DeferredLightHairPS,
		Shader_DeferredLightSssHairPS,
		// 피사계 심도 (docs/features/dof/dof-plan.html, RendererDof.cpp, Shaders/Dof.hlsli): 컴퓨트 다섯
		Shader_DofFocusCS,       // 초점 거리 (화면 점 중앙값) + 지수 감쇠 → 초점 버퍼
		Shader_DofPrepareCS,     // 반해상도 색 + CoC
		Shader_DofTileCS,        // 16 px 타일 최대 CoC (모드 0 줄이기, 1 넓히기)
		Shader_DofGatherCS,      // 앞·뒤 필드 모으기 (scatter-as-gather)
		Shader_DofCompositeCS,   // 전체 해상도 합성 (디버그 뷰 23 = CoC 색)
		// 화면 공간 반사 (docs/features/puddle-water/puddle-water-plan.html, RendererSsr.cpp, Shaders/Ssr.hlsli)
		Shader_SsrTraceCS,       // 반사 광선 추적 → ssrColor (색 + 신뢰도)
		Shader_SsrCompositePS,   // 큐브맵 반사를 SSR 색으로 바꿔치기 (hdr 에 가산)
		Shader_FogPS,            // 안개 (Scene/FogSettings.h): 깊이로 안개를 구해 hdr 에 합성
		// 웅덩이 파동 (같은 계획 3.4, RendererRainWaves.cpp): 컴퓨트 둘
		Shader_RainWaveSimCS,    // 파동 방정식 한 걸음 (h[n−1], h[n] → h[n+1]) + 발이 깎음
		Shader_RainWaveSlopeCS,  // 최신 높이 → 기울기·높이 (프레임 셋 t43)
		// 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html, RendererReflectionProbe.cpp):
		// 컴퓨트 둘
		Shader_ProbeCopyCS,       // 캡처 hdr·깊이 → 원본 큐브 면 하나의 밉 하나 (상자 평균 + 하늘 마스크)
		Shader_ProbePrefilterCS,  // 원본 큐브 → 프로브 배열의 밉 하나 (GGX 중요도 샘플링)
		// 디퍼드 데칼 (docs/features/decal/decal-plan.html, RendererDecal.cpp)
		Shader_DecalVS,           // 상자 (SV_VertexID 36 개)
		Shader_DecalColorPS,      // 색 드로우: GB0·GB2·GB3 블렌딩
		Shader_DecalSurfacePS,    // 노멀·거칠기 드로우: 복사본을 읽어 GB1.xy·GB2.a 덮어쓰기 (3단계)
		Shader_DecalCopyPS,       // GB1 → 노멀 복사본, GB2.a → 거칠기 복사본 (3단계)
		// TSR 식 시간 누적·업스케일 (docs/features/tsr/tsr-plan.html, RendererTsr.cpp, Shaders/Tsr.hlsli)
		Shader_TsrPrepareCS,      // 재구성 깊이 흩뿌리기 + 잠금 밝기 + 거친 밝기 + 반응 마스크 (렌더 크기)
		Shader_TsrAccumulateCS,   // 누적 (출력 크기) → 히스토리·메타·후처리 hdr
		Shader_TsrDepthPS,        // 출력 크기 깊이 (렌더 스케일 < 1)
		Shader_Count
	};
	enum LayoutId : uint32_t
	{
		Layout_Frame,
		Layout_Object,
		Layout_Material,
		Layout_Post,
		Layout_BlurCompute,
		Layout_BlurWeights,
		Layout_ParticleSim,
		Layout_ParticleStep,
		Layout_ParticleDraw,
		Layout_ParticleDepth,
		Layout_ParticleCollide,
		Layout_ParticleSort,
		Layout_ParticleSortStep,
		Layout_GBuffer,
		Layout_Ssao,
		Layout_Temporal,
		Layout_ClusterBin,
		Layout_UICommon,    // b4 UI 상수 + s0 (UI 패스에 하나)
		Layout_UITexture,   // t0 (텍스처마다 하나)
		Layout_Rain,        // b8 비 상수 (빗줄기·튐 패스의 셋 1)
		Layout_Outline,     // b4 외곽선 상수 (외곽선 패스의 셋 2)
		Layout_InstanceCull,   // GPU 컬링 컴퓨트 { b0, t0, t1, u0, u1 } (4단계)
		Layout_OcclusionCull,  // 가림 컬링 { b0, t0, t1, u0, u1, u2, u3 }
		Layout_HiZBuild,       // 가림 컬링 깊이 피라미드 { b0, t23, u0 }
		Layout_Trail,          // 검 궤적 { b8 궤적 상수, t21 단면 배열 } (궤적 패스의 셋 1)
		Layout_Sss,            // 피부 SSS 블러 { b0, b4, t13, t23, t25, t32 } (docs/features/character-materials/character-materials-plan.html 4.7)
		// 피사계 심도 (docs/features/dof/dof-plan.html): 패스마다 쓰는 슬롯만
		// (안 쓰는 UAV 칸을 채우면 두 백엔드가 상태를 검사함)
		Layout_DofFocus,       // { b0, b4, t23, u2 }
		Layout_DofPrepare,     // { b0, b4, t13, t23, t42, u0 }
		Layout_DofTile,        // { b4, t38, u0 } — 줄이기·넓히기 두 셋
		Layout_DofGather,      // { b4, t38, t39, u0, u1 }
		Layout_DofComposite,   // { b0, b4, t13, t23, t40, t41, t42, u0 }
		// 화면 공간 반사 (docs/features/puddle-water/puddle-water-plan.html)
		Layout_SsrTrace,       // { b0, b4, t23, t26, t27, t28, t32, t13, u0 } 컴퓨트
		Layout_SsrComposite,   // { b4, t44 } 합성 PS 의 셋 2 (셋 0 = 프레임, 1 = G-buffer)
		Layout_RainWaveSim,    // { b0, b4, t45, t46, u0 } 웅덩이 파동 한 걸음 (컴퓨트)
		Layout_RainWaveSlope,  // { b4, t45, u0 } 웅덩이 파동 기울기 (컴퓨트)
		Layout_ProbeCopy,      // { b4, t0, t1, u0 } 반사 프로브 복사 (컴퓨트, 밉마다 셋 하나)
		Layout_ProbePrefilter, // { b4, t0, s0, u0 } 반사 프로브 프리필터 (컴퓨트, 밉마다 셋 하나)
		Layout_DecalScene,     // { t23, t26, t32, t33 } 데칼 장면 셋 (뷰마다: 깊이, GB1 또는 복사본, GB4, 거칠기 복사본 또는 흰색)
		Layout_DecalCopy,      // { t26, t27 } 데칼 복사 셋 (뷰마다: GB1, GB2)
		Layout_Decal,          // { b3, t0, t1, t2, s0 } 데칼 셋 (데칼마다)
		Layout_TsrPrepare,     // { b0, b4, t13, t23, t7, t0, u0, u1, u2, u3, u4 } TSR 준비 (컴퓨트, 핑퐁마다 셋 하나)
		Layout_TsrAccumulate,  // { b0, b4, t13, t23, t7, t24, t0, t1, t2, t3, t4, s6, u0, u1, u2 } TSR 누적 (컴퓨트, 핑퐁마다 셋 하나)
		Layout_TsrDepth,       // { b4, t23 } 출력 크기 깊이 PS
		Layout_Count
	};
	// 패스 = (VS, PS, 레이아웃 목록).
	// PSO Desc 의 셰이더·bindingLayouts 가 이 표에서 나오고,
	// 바인딩 대조도 패스 단위로 함 (그 패스의 레이아웃에 선언된 슬롯만 통과).
	// Pass_MainSkin / Pass_ShadowSkin / Pass_ShadowAlphaSkin:
	//   스키닝 메시용 (정점 포맷 PositionColorNormalTexcoordTangentSkin).
	//   스킨 VS 만 다르고 PS·레이아웃은 같음.
	// Pass_GBuffer / Pass_GBufferSkin:
	//   디퍼드 G-buffer (MRT 7장 = 발광 hdr + GB0~GB3 + 속도 + GB4,
	//   재질 셋까지 메인과 같은 레이아웃).
	// Pass_DeferredLight: 풀스크린 라이팅 { 프레임, G-buffer }.
	// Pass_Ssao / Pass_SsaoBlur: 풀스크린 { SSAO }.
	enum PassId : uint32_t
	{
		Pass_Main,
		Pass_Shadow,
		Pass_Sky,
		Pass_Tonemap,
		Pass_Post,
		Pass_MainSkin,
		Pass_ShadowSkin,
		Pass_DebugLine,
		Pass_Particle,
		Pass_GBuffer,
		Pass_GBufferSkin,
		Pass_DeferredLight,
		Pass_Ssao,
		Pass_SsaoBlur,
		Pass_VelocityDebug,
		Pass_MotionBlur,
		Pass_Taa,
		Pass_Ocean,          // OceanVS + OceanPS (메인과 같은 셋)
		Pass_GBufferOcean,   // OceanVS + OceanGBufferPS
		Pass_UI,             // 게임 UI 캔버스 { UI 공통, UI 텍스처 }
		Pass_UIWorld,        // World 캔버스: Pass_UI + 읽기 전용 깊이 검사 (LessEqual, 쓰기 없음)
		Pass_ShadowAlpha,       // ShadowAlphaVS + ShadowAlphaPS (프레임·오브젝트·재질 셋). 컷아웃 재질·디졸브 중인 오브젝트의 그림자
		Pass_ShadowAlphaSkin,   // ShadowAlphaSkinVS + ShadowAlphaPS
		Pass_Rain,              // RainVS + RainPS { 프레임, 비, 파티클 깊이 } — 가산, 깊이 테스트만
		Pass_RainSplash,        // RainSplashVS + RainSplashPS (같은 셋)
		Pass_Outline,           // OutlineVS + OutlinePS { 프레임, 오브젝트, 외곽선 } — 톤 패스 뒤 출력에, 스텐실로 테두리만 (RendererOutline.cpp)
		Pass_OutlineSkin,       // OutlineSkinVS + OutlinePS (같은 셋)
		Pass_MainInstanced,           // 인스턴싱 (3단계): BasicInstancedVS + BasicPS. 셋은 Main 과 같음 (t21 은 오브젝트 셋)
		Pass_GBufferInstanced,        // BasicInstancedVS + GBufferPS
		Pass_ShadowInstanced,         // ShadowInstancedVS (PS 없음)
		Pass_ShadowAlphaInstanced,    // ShadowAlphaInstancedVS + ShadowAlphaPS
		Pass_MainLodFade,             // 메시 LOD 크로스페이드: BasicLodFadeVS + BasicLodFadePS (인스턴스 변형과 같은 셋·정점 레이아웃)
		Pass_GBufferLodFade,          // BasicLodFadeVS + GBufferLodFadePS
		Pass_Trail,                   // TrailVS + TrailPS { 프레임, 궤적, 파티클 깊이 } — 파티클과 같은 상태 (컬링 없음, 깊이 테스트만, 프리멀티플라이드)
		Pass_Lightning,               // LightningVS + LightningPS { 프레임, 번개 (Layout_Trail), 파티클 깊이 } — 후처리 단계, 깊이 없음, 프리멀티플라이드 (알파 0 → 가산)
		Pass_MainHair,                // 머리카락: BasicVS + HairPS (메인과 같은 셋). 포워드로 그릴 때만 씀 — hairDeferred 를 켜면 머리카락은 G-buffer 로 감
		Pass_MainHairSkin,            // BasicSkinVS + HairPS
		Pass_DeferredLightSss,        // ScreenVS + DeferredLightSssPS { 프레임, G-buffer } — RT 0 hdr 가산, RT 1 sssDiffuse 덮어쓰기 (RT 별 블렌드)
		Pass_SssBlurH,                // ScreenVS + SssBlurPS { SSS } — sssDiffuse → sssTemp 덮어쓰기
		Pass_SssBlurV,                // ScreenVS + SssBlurPS { SSS } — sssTemp → hdr 가산 (× 알베도)
		Pass_DeferredLightHair,       // ScreenVS + DeferredLightHairPS { 프레임, G-buffer } — Pass_DeferredLight 와 같은 상태, 머리카락 픽셀도 셰이딩 (3.7)
		Pass_DeferredLightSssHair,    // ScreenVS + DeferredLightSssHairPS — Pass_DeferredLightSss 와 같은 상태 (피부 + 머리카락)
		Pass_SsrComposite,            // ScreenVS + SsrCompositePS { 프레임, G-buffer, SSR } — hdr 가산, 깊이 없음 (디버그 뷰 24 는 덮어쓰기 변형)
		Pass_Fog,                     // ScreenVS + FogPS { 프레임, G-buffer } — hdr 에 합성, 깊이 없음. 불투명·하늘 뒤, 반투명 앞
		Pass_Decal,                   // DecalVS + DecalColorPS { 프레임, 데칼 장면, 데칼 } — 앞면 컬링, 깊이 GreaterEqual·쓰기 끔, RT 별 마스크 블렌딩
		Pass_DecalSurface,            // DecalVS + DecalSurfacePS — Pass_Decal 과 같은 래스터·깊이, 블렌딩 없음 (GB2 A·GB1 RG 마스크)
		Pass_DecalCopy,               // ScreenVS + DecalCopyPS { 데칼 복사 } — 깊이 없음, RT 2 장 덮어쓰기
		Pass_TsrDepth,                // ScreenVS + TsrDepthPS { TSR 깊이 } — 색 없음, 깊이 Always 쓰기 (D24S8, 출력 크기)
		Pass_Count
	};
	// 셋 인덱스 = 그 패스의 PipelineStateDesc::bindingLayouts 인덱스 (CommandList::SetResourceSet 의 첫 인자).
	// 메인 { 프레임, 오브젝트, 재질 }, 그림자 { 프레임, 오브젝트 }, 스카이 { 프레임 }, 후처리 { 후처리 }.
	static constexpr uint32_t kSetFrame = 0;
	static constexpr uint32_t kSetObject = 1;
	static constexpr uint32_t kSetMaterial = 2;
	static constexpr uint32_t kSetPost = 0;
	static constexpr uint32_t kSetParticle = 1;   // 파티클 그리기 { 프레임, 파티클, 깊이 }
	static constexpr uint32_t kSetParticleDepth = 2;
	static constexpr uint32_t kSetGBuffer = 1;                        // 디퍼드 라이팅 { 프레임, G-buffer }
	static constexpr uint32_t kSetSsao = 0;                           // SSAO·블러 { SSAO }
	static constexpr uint32_t kSetSss = 0;                            // 피부 SSS 블러 { SSS }
	static constexpr uint32_t kSetTemporal = 0;                       // 속도 디버그·모션 블러·TAA { 시간 }
	static constexpr uint32_t kSetUICommon = 0;                       // 게임 UI { UI 공통, UI 텍스처 }
	static constexpr uint32_t kSetUITexture = 1;
	static constexpr uint32_t kSetOutline = 2;                        // 외곽선 { 프레임, 오브젝트, 외곽선 }
	static constexpr uint32_t kSetSsr = 2;                            // SSR 합성 { 프레임, G-buffer, SSR }
	static constexpr Format kVelocityFormat = Format::R16G16_FLOAT;   // 속도 RT. uv(이번) − uv(지난), Shaders/Velocity.hlsli
	// 컴퓨트 패스 = (CS, 레이아웃 목록). 그래픽스 패스 표와 따로 둠 — PSO Desc 가 다르고 (ComputePipelineDesc),
	// 바인딩 대조의 스테이지가 Compute 임.
	enum ComputePassId : uint32_t
	{
		ComputePass_Blur,
		ComputePass_BlurWeights,
		ComputePass_ParticleReset,
		ComputePass_ParticleSim,
		ComputePass_ParticleArgs,
		ComputePass_ParticleEmit,
		ComputePass_ParticleSortInit,
		ComputePass_ParticleSortStep,
		ComputePass_ClusterView,
		ComputePass_ClusterTile,
		ComputePass_ClusterCount,
		ComputePass_ClusterScan,
		ComputePass_ClusterFill,
		ComputePass_InstanceCullReset,
		ComputePass_InstanceCull,
		ComputePass_OcclusionReset,   // 가림 컬링 (RendererOcclusion.cpp)
		ComputePass_OcclusionEarly,
		ComputePass_OcclusionLate,
		ComputePass_HiZBuild,
		ComputePass_DofFocus,       // 피사계 심도 (RendererDof.cpp)
		ComputePass_DofPrepare,
		ComputePass_DofTile,
		ComputePass_DofGather,
		ComputePass_DofComposite,
		ComputePass_SsrTrace,       // 화면 공간 반사 (RendererSsr.cpp)
		ComputePass_RainWaveSim,    // 웅덩이 파동 (RendererRainWaves.cpp)
		ComputePass_RainWaveSlope,
		ComputePass_ProbeCopy,      // 반사 프로브 (RendererReflectionProbe.cpp)
		ComputePass_ProbePrefilter,
		ComputePass_TsrPrepare,     // TSR (RendererTsr.cpp)
		ComputePass_TsrAccumulate,
		ComputePass_Count
	};
	static constexpr uint32_t kSetBlurCompute = 0;
	static constexpr uint32_t kSetBlurWeights = 0;
	static constexpr uint32_t kSetParticleSim = 0;
	static constexpr uint32_t kSetParticleCollide = 1;    // 적분 패스만 { 적분, 충돌 }
	static constexpr uint32_t kSetParticleSortStep = 1;   // 정렬 패스 { 정렬, 단계 }
	static constexpr uint32_t kSetClusterBin = 0;         // GPU 클러스터 비닝 { 비닝 } (뷰마다 한 벌)
	static constexpr uint32_t kSetInstanceCull = 0;       // GPU 컬링 { 컬링 } (리셋·컬링 두 패스)
	static constexpr uint32_t kSetOcclusion = 0;          // 가림 컬링 { 컬링 } 또는 { 피라미드 }
	static constexpr uint32_t kSetDof = 0;                // 피사계 심도 다섯 패스 { 그 패스의 셋 }
	static constexpr uint32_t kSetSsrTrace = 0;           // SSR 추적 { 추적 }
	static constexpr uint32_t kSetRainWave = 0;           // 웅덩이 파동 { 시뮬레이션 또는 기울기 }
	static constexpr uint32_t kSetProbe = 0;              // 반사 프로브 { 복사 또는 프리필터 }
	static constexpr uint32_t kSetTsr = 0;                // TSR 준비·누적·깊이 { 그 패스의 셋 }
	static constexpr uint32_t kMaxParticleViews = 2;      // 알파 이미터의 정렬 결과를 따로 두는 뷰: 0 메인, 1 카메라 미리보기
	struct ShaderInfo;                                    // 파일·진입점·스테이지·이름
	struct PassInfo;                                      // 이름·VS·PS·레이아웃 목록
	struct ComputePassInfo;                               // 이름·CS·레이아웃 목록
	static const ShaderInfo kShaders[Shader_Count];
	static const PassInfo kPasses[Pass_Count];
	static const ComputePassInfo kComputePasses[ComputePass_Count];

	// 표(kShaders)의 셰이더를 전부 읽거나 컴파일하고, cbuffer 크기와 패스별 바인딩을 대조한 뒤 핸들을 교체함.
	bool LoadShaders(bool fromSourceOnly);
	// 패스마다: 그 패스의 VS/PS 가 실제로 쓰는 슬롯이 그 패스의 레이아웃에 (그 스테이지로) 선언됐는지 대조함.
	// 한 패스의 레이아웃끼리 레지스터가 겹치는지도 봄. code[i] = ShaderId i 의 바이트코드.
	bool ValidateBindings(const std::vector<uint8_t>* code) const;
	// 표와 현재 셰이더 핸들로 m_passDesc 를 다시 채움 (초기화, 핫리로드 뒤). PSO 핸들 캐시도 비움.
	void BuildPassDescs();
	void CheckHotReload(float totalTime);
	bool CreateSamplers();
	bool CreateLayouts();
	bool CreateShadowResources();

	// 그릴 것을 모음: 오브젝트마다 월드 행렬·경계 구를 한 번 계산하고(m_objects), 서브메시마다 DrawItem 을 만듦.
	// GPU 메시·재질(텍스처 포함)도 여기서 만들어 둠 — Render 가 이 구간을 업로드 묶음으로 감쌈.
	void BuildDrawList(const Scene& scene);
	// 그리기 목록 캐시 (RendererDrawListCache.cpp).
	// RebuildDrawList 는 예전의 BuildDrawList 본문 — 매번 처음부터 만들고,
	// 캐시가 쓸 칸 정보(m_drawCache)를 함께 남김.
	// 이것이 유일한 정답이고, 캐시 경로(ReuseDrawList)는 구조가 그대로일 때 자세만 고침.
	void RebuildDrawList(const Scene& scene);
	bool ReuseDrawList(const Scene& scene);   // 캐시를 쓸 수 없으면 아무것도 바꾸지 않고 false (이유는 m_stats.drawListRebuildReason)
	void VerifyDrawListCache(const Scene& scene);
	void InvalidateDrawListCache() { m_drawCache.valid = false; }
	// ExchangeMotion: 속도 버퍼 표에 이번 값을 남기고 지난 값을 data.prev* 에 넣음. 지난 프레임에 있던 오브젝트면 true.
	// ComputeObjectPose: 오브젝트 하나의 자세 값 (world·역행렬·경계 구·스키닝·강조·디졸브)을 채움.
	// 두 경로가 같은 함수를 써서 결과가 비트 단위로 같음.
	bool ExchangeMotion(ObjectData& data, uint64_t id);
	void ComputeObjectPose(ObjectData& data, const GameObject& object, const Mesh& mesh, const DirectX::XMMATRIX& world, const Highlight* highlight, const Dissolve* dissolve) const;
	// b0: view/proj·화면 크기·클러스터 깊이 분할은 이 카메라·타깃 기준, 나머지는 프레임 공통 값.
	// ssaoReady = 이 뷰에 SSAO 결과가 있음.
	// target: 지난 프레임 카메라 행렬을 읽고 이번 것을 남김 (속도 버퍼). 뷰마다 프레임에 한 번만 부를 것.
	void UploadPerFrameConstants(const Camera& camera, ViewTarget& target, float totalTime, bool ssaoReady);
	void RenderShadowPass(RHI::CommandList& cmd);
	void RenderShadowAtlasPass(RHI::CommandList& cmd, uint32_t atlas);   // atlas 0 = 메인(m_shadowMap), 1 = CSM(m_csmMap). 그 아틀라스의 뷰만 그림
	// 깊이 전용 뷰 하나 (그림자 뷰·비 차폐 맵 공용): b5 에 viewProj 를 올리고
	// 절두체(cullSphere.w > 0 이면 범위 구 포함)로 컬링한 뒤 m_drawList 를 그림.
	// 뷰포트와 렌더 패스는 호출 쪽이 엶.
	// occluder = 참이면 item.occluderPipeline, 아니면 item.shadowPipeline 을 씀.
	// state 는 같은 렌더 패스 안의 뷰끼리 "직전 PSO·메시·재질" 을 이어 씀.
	// draws·culled 에 개수를 더함.
	struct DepthDrawState
	{
		PipelineHandle pipeline;
		const GpuMesh* mesh = nullptr;
		const GpuMaterial* material = nullptr;
	};
	void DrawDepthView(RHI::CommandList& cmd, const DirectX::XMFLOAT4X4& viewProj, const DirectX::XMFLOAT4& cullSphere, bool perspective, bool occluder,
					   DepthDrawState& state, uint32_t& draws, uint32_t& culled);
	// ---- 인스턴싱 (3단계, docs/features/rhi-features/rhi-features-plan.html) ----
	//   UploadInstanceData   BuildDrawList 뒤 프레임에 한 번 — m_objects 의 행렬을 t21 에 올리고,
	//                        인스턴스 스트림 용량을 맞춤.
	//   PrepareInstanceRuns  패스(뷰)마다 보이는 항목 목록을 배치로 나누고
	//                        스트림을 올린 뒤 슬롯 1 에 꽂음.
	void UploadInstanceData();
	ResourceSetHandle CreateObjectSet(BufferHandle instances);   // Layout_Object { b1, b7, b13, b9, t21 }
	// withFade: m_visibleFade(같은 길이)의 값을 스트림 번호 위 비트에 실음 —
	// 0 이 아닌 항목은 크로스페이드 배치 (DrawItems 만).
	void PrepareInstanceRuns(RHI::CommandList& cmd, bool withFade = false);
	static bool SameInstanceKey(const DrawItem& a, const DrawItem& b)
	{
		return a.instanceable && b.instanceable && a.pipeline == b.pipeline && a.gpuMaterial == b.gpuMaterial && a.gpuMesh == b.gpuMesh &&
			   a.indexStart == b.indexStart && a.indexCount == b.indexCount;
	}
	// 뷰 하나의 씬 패스 (메인·미리보기 공통): view.hdr + view.depth 에 불투명 드로우와 스카이박스를 그림.
	// b0 는 호출 전에 그 카메라로 올려 둘 것. 끝나면 view.hdr 는 ShaderResource 상태임.
	// 패스 두 개:
	//   (1)  불투명·스카이박스·블렌딩 항목 (깊이 씀)
	//   (2)  파티클·디버그 선 (깊이 읽기 전용 — 셰이더가 깊이를 SRV 로도 읽음)
	// viewIndex 0 = 메인 뷰: (1) 과 (2) 사이에서 파티클을 시뮬레이션함 (프레임에 한 번).
	// 알파 이미터는 뷰마다 정렬함.
	// 끝나면 view.depth 는 (2) 를 열었으면 DepthRead, 아니면 DepthWrite 상태임.
	void RenderScenePass(RHI::CommandList& cmd, const Scene& scene, ViewTarget& view, const Camera& camera, const char* debugName, uint32_t viewIndex);
	// 씬 패스의 드로우 루프 (절두체 컬링). mode 가 어느 항목을 그릴지 정함:
	//   All         포워드 프레임: 불투명 전부 → 하늘 → 블렌딩 (예전 경로)
	//   GBuffer     디퍼드 G-buffer 패스: deferred 항목만 (G-buffer PSO)
	//   ForwardRest 디퍼드 프레임의 포워드 패스: deferred 가 아닌 불투명 → 하늘 → 블렌딩
	//   ForwardOpaque · Blended  안개가 있는 디퍼드 프레임: ForwardRest 를 둘로 나눔 (불투명 → 하늘, 안개 패스, 블렌딩)
	enum class DrawMode : uint8_t
	{
		All,
		GBuffer,
		ForwardRest,
		ForwardOpaque,
		Blended
	};
	// camera = 그리는 카메라 (반투명 정렬의 눈 위치),
	// cullCamera = 오브젝트 절두체 컬링 카메라 (보통 같음, 고정 중 메인 뷰는 사본).
	// gpuCulled: 메인 뷰이고 이번 프레임 GPU 컬링을 디스패치했음 —
	// BuildInstanceCull 의 배치는 CPU 컬링 없이 간접 드로우로 그림.
	// occlusion: 메인 뷰 G-buffer 패스이고 가림 컬링 중 — IsOcclusionItem 항목은 DrawOcclusionBatches 가 간접 드로우로 그림.
	void DrawItems(RHI::CommandList& cmd, const Scene& scene, const Camera& camera, const Camera& cullCamera, DrawMode mode, bool gpuCulled = false, bool occlusion = false);
	// ---- GPU 컬링 (4단계, Graphics/RendererInstanceCull.cpp) ----
	//   BuildInstanceCull     UploadInstanceData 뒤 프레임에 한 번 —
	//                         정렬된 전체 목록에서 배치(같은 키 2 개 이상)와 후보를 만들어 올림.
	//   DispatchInstanceCull  렌더 패스 밖, MainPass 앞 — 리셋 CS → 컬링 CS 순서로 실행하고,
	//                         인자는 IndirectArgument, 스트림은 VertexBuffer 상태로 둠.
	// 두 함수 중 하나라도 못 하면 m_gpuCullThisFrame = false 로 두고 3단계 CPU 경로로 그림.
	void BuildInstanceCull(const Camera& cullCamera);
	void DispatchInstanceCull(RHI::CommandList& cmd);
	void ReadInstanceCullVerify();   // --verify-gpu-culling: kFrameCount 프레임 이상 지난 리드백을 읽어 비교 (기다리지 않음)
	bool EnsureInstanceCullCapacity(uint32_t candidates, uint32_t batches);
	void DestroyInstanceCull();
	// ---- 가림 컬링 (순서는 Graphics/RendererOcclusion.cpp 머리말) ----
	static bool IsOcclusionItem(const DrawItem& item) { return item.deferred && !item.blended && item.instanceable && !item.lod; }
	void BuildOcclusionCull(const Camera& camera);
	void DispatchOcclusionEarly(RHI::CommandList& cmd);
	void DispatchOcclusionLate(RHI::CommandList& cmd);
	void DrawOcclusionBatches(RHI::CommandList& cmd, uint32_t pass);   // pass 0 = 앞, 1 = 뒤
	void ReadOcclusionStats();
	bool EnsureOcclusionResources(uint32_t candidates, uint32_t batches);
	void DestroyOcclusionCull();
	// 이 뷰가 오브젝트 컬링에 쓸 카메라: 고정 중이고 objects 항목이 켜져 있으면 메인 뷰(viewIndex 0)만 사본.
	const Camera& ObjectCullCamera(const Camera& drawCamera, uint32_t viewIndex) const
	{
		return m_cullFrozen && m_cullFreezeParts.objects && viewIndex == 0 ? m_cullFreezeCamera : drawCamera;
	}

	// ---- 디퍼드 (2단계, RendererDeferred.cpp) ----
	// G-buffer 에 담을 수 있는 재질인가: 불투명(블렌딩 아님)·조명 받음(unlit 아님)·투과 0·코팅 노멀 맵 없음.
	bool CanUseDeferred(const Material& material) const;
	// 이번 프레임 이 뷰를 디퍼드로 그리는가: 설정이 켜져 있고, G-buffer 가 있고, 디버그 뷰가 5(UV)가 아님.
	bool UseDeferred(const ViewTarget& view) const;
	bool CreateGBuffer(ViewTarget& view, const std::string& base);   // CreateViewTarget 이 부름. 실패해도 뷰는 유효 (포워드로 감)
	void DestroyGBuffer(ViewTarget& view);
	// 디퍼드 씬 패스: G-buffer 패스 → (SSAO) → 라이팅 패스 → 포워드 패스. RenderScenePass 가 디퍼드일 때 부름.
	void RenderDeferredScene(RHI::CommandList& cmd, const Scene& scene, ViewTarget& view, const Camera& camera, const char* debugName, uint32_t viewIndex);
	PipelineHandle GetGBufferPipelineFor(const Material& material, VertexFormat vertexFormat, bool mirrored, bool ocean = false, bool instanced = false, bool lodFade = false);
	PipelineHandle GetDeferredLightPipeline(bool hair = false);   // hair: 머리카락 변형 (그리기 목록에 디퍼드 머리카락이 있는 프레임)

	// ---- 3a·3b: 조명 컬링·그림자 우선순위·클러스터 (RendererClusters.cpp) ----
	// 조명 하나의 경계 구 (월드). 방향광은 w < 0 (무한). 스팟은 원뿔을 담는 가장 작은 구, 포인트는 (위치, 범위).
	static DirectX::XMFLOAT4 ComputeLightBounds(const GpuLight& light);
	// 뷰 z → 클러스터 슬라이스 식의 계수 (b0 clusterDepth). 원근: (Z / log2(f/n), −Z · log2(n) / log2(f/n), 1, 0),
	// 직교: (Z / (f − n), −n · Z / (f − n), 0, 0). 셰이더 ClusterSlice 와 C++ 비닝이 같은 식을 씀.
	static DirectX::XMFLOAT4 ClusterDepthParams(const Camera& camera);
	// 3a: 메인 카메라 절두체로 지역광을 거르고 (m_lightVisible),
	// 그림자 후보의 점수를 매겨 높은 순으로 정렬한 조명 번호 목록을 만듦.
	void CullLights(const Camera& camera);
	// 클러스터 비닝: 이 카메라·타깃 크기로 상자 3456 개의 조명 목록을 만듦
	// (m_clusterGridScratch / m_clusterIndexScratch[viewIndex]).
	// 메인·미리보기 두 뷰를 Prepare 에서 미리 만들어 두고 (버퍼 크기를 한 번에 맞춤),
	// 각 뷰 패스 직전에 UploadClusters 로 올림.
	void BuildClusters(const Camera& camera, uint32_t width, uint32_t height, uint32_t viewIndex);
	// t30·t31 용량을 두 뷰 중 큰 쪽에 맞춤 (모자라면 두 배씩, 상한 kMaxClusterLightRefs).
	// 다시 만들면 프레임 셋도 다시 만들게 함.
	void EnsureClusterCapacity();
	void UploadClusters(uint32_t viewIndex);   // t30·t31 에 그 뷰의 목록을 올림 (Dynamic — 클러스터드가 꺼져도 프레임마다 올림)

	// ---- GPU 클러스터 비닝 (RendererClusterBin.cpp, docs/features/deferred-clustered-ssao/gpu-cluster-binning-record.html) ----
	// 이번 프레임에 GPU 경로를 쓸 수 있는가: 설정이 켜져 있고, 컴퓨트 파이프라인 다섯 개와 버퍼가 준비됨.
	// 버퍼는 조명 버퍼 용량에 맞춰 (다시) 만듦 — UploadLights 뒤에 부름.
	bool PrepareGpuClusters();
	// Prepare 구간: t7 (월드 경계 구) 를 올리고, 뷰의 b13 (뷰 행렬·투영 항·슬라이스 경계) 을 올림.
	// 메인 뷰는 지난 통계도 읽음.
	void UploadLightBounds();
	void UploadClusterBinConstants(const Camera& camera, uint32_t viewIndex);
	void ReadGpuClusterStats();
	// 렌더 패스 밖에서: 디스패치 다섯 번 → t30·t31 (GPU 버퍼) 을 ShaderResource 로.
	// 메인 뷰는 통계를 Staging 으로 복사.
	void DispatchClusterBinning(RHI::CommandList& cmd, uint32_t viewIndex);
	void DestroyGpuClusterResources();

	// ---- SSAO (5단계, RendererSsao.cpp) ----
	bool CreateSsaoTargets(ViewTarget& view, const std::string& base);
	void DestroySsaoTargets(ViewTarget& view);
	void UploadSsaoConstants(const SsaoSettings& settings);   // b12. 커널은 설정의 sampleCount 가 바뀔 때만 다시 만듦
	// depth (DepthRead) 와 GB1 (ShaderResource) 을 읽어 ssaoRaw → 블러 → ssaoBlur.
	// 끝나면 ssaoBlur 가 ShaderResource.
	void RenderSsao(RHI::CommandList& cmd, ViewTarget& view);
	PipelineHandle GetSsaoPipeline(bool blur);

	// ---- 피부 SSS (docs/features/character-materials/character-materials-plan.html 4.5~4.7, RendererSss.cpp) ----
	bool CreateSssTargets(ViewTarget& view, const std::string& base);
	void DestroySssTargets(ViewTarget& view);
	// b4 를 올림 (커널은 표본 수가 바뀔 때만 다시 만듦). vertical = 세로 (마지막) 패스.
	void UploadSssConstants(bool vertical);
	// 들어올 때: sssDiffuse 가 RenderTarget (라이팅이 막 씀), 깊이 DepthRead, GB0·GB4 ShaderResource.
	// 가로 → sssTemp, 세로 → hdr 가산.
	void RenderSss(RHI::CommandList& cmd, ViewTarget& view, const Camera& camera, bool mainView);
	// 피부 항목 경계 구를 이 카메라 화면에 투영해 합친 사각형 (픽셀).
	// false = 화면 전체 (경계를 모르는 스키닝 메시, near 에 걸침, 설정 끔).
	bool ComputeSkinScreenRect(const Camera& camera, uint32_t width, uint32_t height, Viewport& rect) const;
	PipelineHandle GetSssPipeline(PassId pass);
	// 이번 프레임에 SSS 를 돌리는가:
	// 설정이 켜짐 + 이 뷰에 타깃 + 그리기 목록에 디퍼드 피부 + 디버그 뷰 0·20·21 + PSO 를 만들 수 있음
	bool UseSss(ViewTarget& view);
	bool EnsureSssTargets(ViewTarget& view);
	// 디버그 선 (본·Raycast 등). 선은 Engine 이 소유한 DebugDraw 가 모으고, Renderer 는 읽기만 함:
	// UploadDebugLines 가 그 월드 공간 선 목록을 프레임마다 동적 정점 버퍼에 올리고,
	// DrawDebugLines 가 효과 패스 끝(파티클·비 뒤)에 깊이 테스트 없이 그림.
	void UploadDebugLines(const DebugDraw& debugDraw);
	void DrawDebugLines(RHI::CommandList& cmd);
	PipelineHandle GetDebugLinePipeline();

	// ---- 게임 UI 캔버스 (RendererUI.cpp) ----
	//   UploadUI          업로드 구간 안에서 텍스처를 읽고(셋을 캐시함) 정점·인덱스·캔버스 행렬을
	//                     프레임에 한 번 올림. 목록이 비면 아무것도 올리지 않고 m_uiReady = false 로 둠
	//                     (D3D12: 그 프레임에 쓰지 않은 Dynamic 버퍼는 묶지 않음).
	//   RenderCanvasPass  뷰 하나(0 메인, 1 미리보기)의 명령을 target 에 UNORM 뷰로 그리고
	//                     endState 로 돌려놓음. 명령이 없으면 아무것도 안 함.
	void UploadUI(const Scene& scene);
	// depth: 그 뷰의 깊이 (World 캔버스가 장면에 가려짐). 비어 있으면 World 캔버스 명령을 건너뜀.
	void RenderCanvasPass(RHI::CommandList& cmd, uint32_t viewIndex, TextureHandle target, TextureHandle depth, ResourceState endState, uint32_t width, uint32_t height);
	PipelineHandle GetUIPipeline();
	ResourceSetHandle GetUITextureSet(TextureHandle texture);
	void UploadUIAtlas(UIAtlasImage& atlas);
	void DestroyUIResources();

	// ---- GPU 파티클 (VFX, RendererParticles.cpp) ----
	// BuildDrawList 가 이미터를 모으고 (CollectEmitter),
	// 업로드 구간 안에서 버퍼·셋을 맞추고 상수를 올림 (UpdateParticleEmitters).
	// RenderScenePass 가 메인 뷰 패스 1 (불투명 깊이) 뒤에 컴퓨트로 한 번 시뮬레이션함 (SimulateParticles).
	// 그 뒤 뷰마다 알파 이미터를 정렬하고 (SortParticles),
	// 읽기 전용 깊이 패스 2 에서 그림 (DrawParticles — 메인·미리보기 뷰가 같은 버퍼를 읽음).
	// 구조·원리: docs/features/vfx-gpu-particles/vfx-gpu-particles-record.html 12장.
	void CollectEmitter(const GameObject& object, const DirectX::XMMATRIX& world);
	void UpdateParticleEmitters(float totalTime, const Camera& camera);
	void SimulateParticles(RHI::CommandList& cmd, const ViewTarget& view);
	void SortParticles(RHI::CommandList& cmd, uint32_t viewIndex);   // 알파 이미터만. 렌더 패스 밖, 그 뷰의 파티클 패스 전
	void DrawParticles(RHI::CommandList& cmd, const ViewTarget& view, uint32_t viewIndex);
	bool EnsureParticleSortSteps(uint32_t count);   // count (2 의 거듭제곱) 를 정렬할 단계 상수 버퍼·셋까지 만듦
	PipelineHandle GetParticlePipeline();
	void DestroyGpuEmitters();

	// ---- 검 궤적 (RendererTrails.cpp, docs/features/sword-trail/sword-trail-plan.html) ----
	// BuildDrawList 가 TrailRenderer 를 모음
	// (CollectTrail — 상태를 바꾸지 않아 캐시 검증이 두 번 불러도 같음).
	// 업로드 구간에서 UpdateTrails 가 프레임에 한 번 단면을 기록·보간해 올림.
	// 씬 패스의 두 번째 패스 (깊이 읽기 전용) 에서 파티클 앞에 DrawTrails 를 부름.
	void CollectTrail(const GameObject& object, const DirectX::XMMATRIX& world);
	void UpdateTrails();
	void DrawTrails(RHI::CommandList& cmd, const ViewTarget& view);
	PipelineHandle GetTrailPipeline();
	void ClearTrailHistory();   // 기록만 비움 (GPU 버퍼는 둠). 씬 불러오기·재생 시작/정지·카메라 컷 (ResetTemporalHistory)
	void DestroyTrails();

	// ---- 낙뢰 (RendererLightning.cpp, docs/features/lightning/lightning-plan.html) ----
	// 프레임 앞에서 ComputeEffectDt 로 효과 dt 를 구함.
	// 조명·b0 을 올리기 전에 AdvanceLightning 이 번개 시간·낙뢰 시작·모양·곡선과
	// 임시 점광원·전역 번쩍임을 정함.
	// BuildDrawList 가 CollectLightning 으로 모으고 (상태를 바꾸지 않음),
	// 업로드 구간에서 UpdateLightning 이 목록을 맞추고 버퍼를 올림.
	// ApplyHdrEffects 의 블러 뒤·블룸 앞에서 DrawLightning 을 부름.
	void ComputeEffectDt(float totalTime);
	void AdvanceLightning(const Camera& camera);
	void CollectLightning(const GameObject& object, const DirectX::XMMATRIX& world);
	void UpdateLightning();
	void DrawLightning(RHI::CommandList& cmd, const ViewTarget& view);

	// ---- 피사계 심도 (docs/features/dof/dof-plan.html, RendererDof.cpp) ----
	// CPU: 이 뷰의 카메라로 렌즈 값·목표 초점 거리를 계산해 view.dof 에 둠 (오브젝트 방식은 scene 에서 경계를 찾음). ApplyHdrEffects 전에 부름.
	void PrepareDof(const Scene& scene, const Camera& camera, ViewTarget& view, bool mainView);
	// GPU: 초점 → 준비 → 타일 줄이기·넓히기 → 모으기 → 합성 (hdr → post.temp → hdr 복사).
	// TAA 뒤·모션 블러 앞 (ApplyHdrEffects).
	// 디버그 뷰 23 이면 초점 → 합성 (CoC 색) 만. 들어올 때·나갈 때 hdr 는 ShaderResource, 깊이는 DepthRead.
	void RenderDof(RHI::CommandList& cmd, ViewTarget& view);
	bool EnsureDofTargets(ViewTarget& view);
	void DestroyDofTargets(ViewTarget& view);
	bool CreateDofCompositeSet(ViewTarget& view);
	void UploadDofConstants(const DofViewState& state, float passMode);
	void ReadDofFocus();   // 리드백 링에서 다 된 복사를 읽음 (메인 뷰의 PrepareDof 처음)

	// ---- 화면 공간 반사 (docs/features/puddle-water/puddle-water-plan.html, RendererSsr.cpp) ----
	// 이 뷰에 SSR 을 돌리는가: 설정 켬 + 디퍼드 + 디버그 뷰 0·24 + 컴퓨트·PSO·타깃 (타깃은 여기서 처음 만듦).
	bool UseSsr(ViewTarget& view);
	// 디퍼드 라이팅·SSS 뒤, 포워드 앞 (RenderDeferredScene).
	// 들어올 때 hdr 는 RenderTarget, 깊이는 DepthRead, G-buffer 는 ShaderResource.
	// 추적 (컴퓨트, hdr → ssrColor) → 합성 (PS, hdr 에 가산). 나갈 때 hdr 는 RenderTarget.
	void RenderSsr(RHI::CommandList& cmd, ViewTarget& view, bool mainView);
	bool EnsureSsrTargets(ViewTarget& view);
	void DestroySsrTargets(ViewTarget& view);
	PipelineHandle GetSsrCompositePipeline(bool debug);
	// ---- 안개 (RendererDeferred.cpp) ----
	// 이번 프레임 이 뷰에 안개를 그리는가 (b0 의 fogSky.y 와 그리는 순서가 같은 조건을 봄)
	bool UseFog(const ViewTarget& view) const;
	// hdr 에 안개를 합성함. 깊이는 DepthWrite 로 들어와 DepthWrite 로 나감. 볼륨 포그의 격자 계산은 이 앞에 넣음
	void RenderFog(RHI::CommandList& cmd, ViewTarget& view, const std::string& base);
	PipelineHandle GetFogPipeline();

	// ---- 웅덩이 파동 (docs/features/puddle-water/puddle-water-plan.html 3.4~3.6·4.3, RendererRainWaves.cpp) ----
	// PrepareRain 다음 (업로드 구간 안): 격자 중심·이동 칸, 걸음 수, 발 목록 → m_frameWave, b0 rainWave 값. 텍스처도 여기서 맞춤.
	void PrepareRainWaves(const Scene& scene, const Camera& camera);
	// 렌더 패스 밖, 프레임 셋을 꽂기 전: 시뮬레이션 × 걸음 수 → 기울기.
	// 끝나면 기울기·높이 텍스처는 ShaderResource (프레임 셋 t43).
	void DispatchRainWaves(RHI::CommandList& cmd);
	bool EnsureRainWaveTargets(uint32_t resolution);
	void DestroyRainWaveTargets();
	void ClearRainWaveHeights();   // 다음 걸음이 높이 0 에서 시작하게 (텍스처를 지우는 대신 "지움" 표시 — 첫 걸음이 이전 높이를 읽지 않음)

	// ---- 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html, RendererReflectionProbe.cpp) ----
	// Prepare (UploadPerFrameConstants 앞): 씬의 ReflectionProbe 를 모아 정렬하고 배열 번호를 배정한 뒤,
	// 다시 찍을 프로브 하나를 고름.
	// 찍힌 적 있는 프로브만 m_frameProbes (b0 probeParams·probeData) 에 들어감.
	void PrepareReflectionProbes(const Scene& scene);

	// ---- 디퍼드 데칼 (docs/features/decal/decal-plan.html, RendererDecal.cpp) ----
	// Prepare (업로드 구간 안): 씬의 Decal·DecalPool 을 모아 sortOrder 순으로 정렬하고 데칼 (풀은 칸) 마다 상수·셋을 맞춤 (m_frameDecals).
	void PrepareDecals(const Scene& scene);
	// RenderDeferredScene 의 G-buffer 패스 바로 뒤 (계획 4.3 의 1a).
	// 이 뷰에 보이는 데칼이 없으면 배리어도 하지 않음 (화면이 비트 단위로 같음).
	// includeRuntime = false 면 풀 데칼을 빼고 그림
	// (반사 프로브 캡처 — 그 순간의 총자국이 반사에 굳지 않게, 계획 6단계).
	void RenderDecals(RHI::CommandList& cmd, ViewTarget& view, const Camera& camera, bool mainView, bool includeRuntime);
	void DestroyDecals();
	enum DecalPipelineKind : uint32_t { DecalPipeline_Color3, DecalPipeline_Color4, DecalPipeline_Surface, DecalPipeline_Copy, DecalPipeline_Count };
	PipelineHandle GetDecalPipeline(DecalPipelineKind kind);
	bool EnsureDecalCopyTargets(ViewTarget& view);
	void DestroyDecalCopyTargets(ViewTarget& view);
	static Format GBufferFormat(uint32_t index);   // GB0~GB4 포맷 (RendererDeferred.cpp 의 kGBufferFormats)
	// 프레임 끝 (메인·미리보기 패스 뒤): 고른 프로브의 6 면을 캡처 뷰에 그리고 복사·프리필터.
	// 결과는 다음 프레임부터 보임.
	void CaptureReflectionProbe(RHI::CommandList& cmd, const Scene& scene, float totalTime);
	bool EnsureProbeTargets();
	void DestroyProbeTargets();
	TextureHandle ProbeArrayForFrameSet() const;   // t47: 배열이 있으면 배열, 없으면 1² 검은 배열
	bool CreateProbeEmptyArray();                  // 1² 검은 큐브 배열 (Initialize)
	PipelineHandle GetLightningPipeline();
	void ClearLightningHistory();   // 진행 중 낙뢰를 끊고 첫 낙뢰 대기를 다시 시작 (ResetTemporalHistory)
	void DestroyLightning();

	// ---- Gerstner 바다 (RendererOcean.cpp, docs/features/ocean-gerstner/ocean-gerstner-plan.html) ----
	// BuildDrawList 가 오브젝트마다 CollectOcean 을 불러 첫 번째 바다의 파도를 이번 프레임 것으로 모음
	// (참 = 이 오브젝트가 바다).
	// 그 뒤 UploadOceanConstants 가 b9 에 위상을 올림 — 바다가 없어도 프레임마다 한 번 (파도 0 개).
	bool CollectOcean(const GameObject& object, const DirectX::XMMATRIX& world);
	void UploadOceanConstants(float totalTime);

	// ---- 비 (RendererRain.cpp, docs/features/rain/rain-plan.html) ----
	//   PrepareRain              첫 번째 Rain 을 찾아 이번 프레임 값 (빗방울 수, 차폐 맵 위치, 젖음 보간) 을
	//                            정하고 차폐 맵을 맞춤. b0 를 올리기 전에 부름
	//                            (UploadPerFrameConstants 가 m_frameRain 의 b0 칸을 씀).
	//   UploadRainConstants      b8 을 올림 (비가 있을 때만).
	//   RenderRainOcclusionPass  그림자 패스 다음에 위에서 내려다본 깊이를 그림.
	//   DrawRain                 씬 패스의 두 번째 패스 (깊이 읽기 전용) 안에서 빗줄기와 튐을 그림.
	void PrepareRain(const Scene& scene, const Camera& camera, float totalTime);
	void UploadRainConstants();
	void RenderRainOcclusionPass(RHI::CommandList& cmd);
	void DrawRain(RHI::CommandList& cmd, const ViewTarget& view);
	PipelineHandle GetRainPipeline(bool splash);
	// 비 셋 { b8, t0 = 튐 플립북 (없으면 흰색), s0 }.
	// UpdateRainSet: 꽂을 텍스처나 텍스처 캐시 세대가 바뀌었으면 다시 만듦.
	ResourceSetHandle CreateRainSet(TextureHandle splashTexture);
	void UpdateRainSet(TextureHandle splashTexture);
	void DestroyRainResources();

	// ---- 선택 외곽선 (RendererOutline.cpp, docs/features/rhi-features/rhi-features-plan.html 2단계) ----
	// 톤 패스 뒤 출력(output)에 스텐실 두 번 그리기: 찍기(스텐실 = 1) → 부풀린 외곽선(스텐실 ≠ 1 인 곳만).
	// 깊이는 메인 뷰의 D24S8 (스텐실을 쓰므로 쓰기 가능한 DSV).
	// 대상이 없으면 아무것도 안 함.
	void RenderOutlinePass(RHI::CommandList& cmd, TextureHandle output, TextureHandle depth, uint32_t width, uint32_t height);
	PipelineHandle GetOutlinePipeline(bool skinned, bool mark);
	struct GpuEmitter;
	void DestroyGpuEmitter(GpuEmitter& gpu, bool includeConstants);   // includeConstants = false: 크기 변경 (b8 버퍼는 다시 씀)
	void DrawSkybox(RHI::CommandList& cmd);                           // 전체 화면 삼각형 하나 (Draw(3), 정점 버퍼 없음)
	// HDR: 씬 패스가 그린 HDR 텍스처(hdrSet 의 t13)를 읽어 노출·ACES 를 적용하고 output 에 sRGB 로 씀.
	// output 은 RenderTarget 으로 전이했다가 끝나면 outputAfter 로 둠. HDR 텍스처는 이미 ShaderResource
	// 상태여야 함. srcW/srcH = HDR 텍스처 크기, dstW/dstH = output 크기 (썸네일은 더 작음).
	// skipGrade 가 참이면 색 효과(GreyScale 등)를 건너뜀.
	void RenderTonemapPass(RHI::CommandList& cmd, ResourceSetHandle hdrSet, TextureHandle output, ResourceState outputAfter, const char* debugName, uint32_t srcW, uint32_t srcH, uint32_t dstW, uint32_t dstH, bool skipGrade = false);
	// 풀스크린 후처리 패스 하나 (톤매핑·블러·블룸 공통). 출력의 상태 전이(→ RenderTarget → after),
	// 패스 시작·끝, Draw(3), 통계까지 함. 입력 셋(t13)이 가리키는 텍스처는 이미 ShaderResource 상태여야 하고,
	// PostParams(b4)는 호출 전에 UploadPostParams 로 올려 둘 것. 텍스처의 현재 상태는 RHI 가 추적하므로
	// "지금 무슨 상태인지"는 넘기지 않음.
	struct PostPassDesc
	{
		PipelineHandle pipeline;
		ResourceSetHandle input;
		TextureHandle output;
		ResourceState outputAfter = ResourceState::ShaderResource;
		LoadOp load = LoadOp::DontCare;   // 덧그리는 패스(블룸 합성)는 Load
		bool srgbView = false;
		const char* debugName = "";
	};
	void RenderPostPass(RHI::CommandList& cmd, const PostPassDesc& desc);

	// HDR 구간 후처리 (RendererPost.cpp). 타깃(메인·카메라 미리보기)마다 스크래치 텍스처를 하나씩 가짐.
	// 효과는 hdr 텍스처 안에서 "제자리"로 끝남 —
	// 마지막 패스가 결과를 hdr 에 되돌려 쓰므로 톤 패스의 입력(ViewTarget::hdrSet)은 그대로임.
	// 스크래치는 효과가 켜질 때 처음 만들고, 타깃 크기가 바뀌면 다시 만듦.
	struct PostScratch
	{
		static constexpr uint32_t kBloomLevels = 5;
		struct BloomLevel
		{
			TextureHandle texture;   // 레벨 i 는 hdr 의 1/2^(i+1) 크기
			ResourceSetHandle set;   // Layout_Post: t13 = texture
			uint32_t width = 0;
			uint32_t height = 0;
		};
		uint32_t width = 0;   // 이 스크래치가 맞춘 hdr 크기. 바뀌면 전부 다시 만듦
		uint32_t height = 0;
		TextureHandle temp;          // 블러 가로 패스의 결과, 모션 블러·DOF 의 출력 (hdr 와 같은 크기·포맷). 처음 쓸 때 만듦
		ResourceSetHandle tempSet;   // Layout_Post: t13 = temp
		// 컴퓨트 블러의 셋 (Layout_BlurCompute: b4, t13 입력, u0 출력). [0] 가로 = hdr → temp, [1] 세로 = temp → hdr.
		// hdr 를 가리키므로 hdr 가 다시 만들어지면 같이 버려야 함 — DestroyViewTarget 이 DestroyPostScratch 를 부름.
		ResourceSetHandle blurComputeSets[2];
		int8_t blurPath = -1;             // 지난 프레임의 블러 경로 (0 PS, 1 컴퓨트). 바뀔 때만 로그를 남김 (검증용)
		BloomLevel bloom[kBloomLevels];   // 블룸 축소 체인. 블룸이 처음 켜질 때 만듦
		uint32_t bloomCount = 0;
	};
	struct ViewTarget
	{
		TextureHandle color;                    // 최종 출력 RGBA8 (TYPELESS: sRGB RTV + UNORM SRV, ImGui 가 읽음). 게임 모드의 메인 뷰는 비어 있음 — 백버퍼에 씀
		TextureHandle depth;                    // D24S8. DepthStencil | ShaderResource 라 후처리가 SRV 로 읽을 수 있음
		TextureHandle hdr;                      // R16G16B16A16_FLOAT. 씬 패스의 렌더 타깃
		ResourceSetHandle hdrSet;               // Layout_Post: t13 = hdr (톤 패스·후처리의 입력)
		ResourceSetHandle particleDepthSet;     // Layout_ParticleDepth: t23 = depth (파티클 PS, 소프트 파티클)
		ResourceSetHandle particleCollideSet;   // Layout_ParticleCollide: b9, t23 = depth (파티클 적분 CS, 충돌. 메인 뷰만 씀)
		PostScratch post;                       // 블러·블룸 스크래치 (hdr 크기를 따름)
		// 디퍼드 (2단계): G-buffer 5장 (배치는 Shaders/GBuffer.hlsli)
		// + 라이팅 PS 가 읽는 셋 (t23 깊이, t25~t28, t29 SSAO, t32 GB4)
		TextureHandle gbuffer[5];   // GB0~GB3, GB4 (셰이딩 모델) — RendererDeferred.cpp kGBufferFormats
		ResourceSetHandle gbufferSet;
		// SSAO (5단계): 원본(raw)과 블러 결과. R8_UNORM, 뷰 크기. ssaoSet = { b0, b12, t23 깊이, t26 노멀, t29 흰색 },
		// ssaoBlurSet = 같은 것에 t29 = ssaoRaw. 라이팅은 G-buffer 셋의 t29 로 ssaoBlur 를 읽음.
		TextureHandle ssaoRaw;
		TextureHandle ssaoBlur;
		ResourceSetHandle ssaoSet;
		ResourceSetHandle ssaoBlurSet;
		// 피부 SSS (docs/features/character-materials/character-materials-plan.html 4.7).
		// 라이팅의 피부 확산 조도 (sssDiffuse) 와 가로 블러 결과 (sssTemp).
		// 포맷은 R16G16B16A16_FLOAT (R11G11B10 은 피부에서 4 LSB 차이), 뷰 크기임.
		//   sssSetH  Layout_Sss { b0, b4, t13 sssDiffuse, t23 깊이, t25 GB0, t32 GB4 }
		//   sssSetV  나머지 슬롯은 같고 t13 만 sssTemp
		// 못 만들면 이 뷰는 SSS 없이 그림 (HasSss false).
		// 지연 생성 (docs/features/character-materials/character-materials-stage5-plan.html 3.1):
		// G-buffer 와 같이 만들지 않고 이 뷰가 SSS 를 처음 돌릴 때 만듦 (EnsureSssTargets).
		// 한 번 만들면 피부가 사라져도 남김.
		//   sssName    디버그 이름 앞머리
		//   sssFailed  만들기 실패 (G-buffer 를 다시 만들 때까지 다시 시도하지 않음)
		std::string sssName;
		bool sssFailed = false;
		TextureHandle sssDiffuse;
		TextureHandle sssTemp;
		ResourceSetHandle sssSetH;
		ResourceSetHandle sssSetV;
		bool HasSss() const { return sssSetV.IsValid(); }
		// 속도 버퍼 (R16G16_FLOAT, 뷰 크기): G-buffer 패스·포워드 패스가 씀.
		// temporalSet = Layout_Temporal { b0, b4, t13 hdr, t23 깊이, t7 속도, t24 흰 텍스처, s6 } —
		// 모션 블러가 읽음 (속도 디버그는 velocityDebugSet). temporal = 지난 프레임 카메라 (속도의 "이전").
		TextureHandle velocity;
		ResourceSetHandle temporalSet;
		ResourceSetHandle velocityDebugSet;   // 같은 레이아웃, t13 = 흰 텍스처 — 속도 디버그는 hdr 에 쓰므로 hdr 를 입력으로 꽂지 않음 (SRV·RTV 겹침)
		// TAA 히스토리 (RGBA16F 두 장, 핑퐁). TAA 가 처음 켜질 때 만듦 (EnsureTaaTargets).
		// taaSet[i] = 시간 셋 (t13 hdr, t24 history[1−i]) 이고 출력은 history[i].
		// historyPostSet[i] = 후처리 셋 (t13 history[i]) — 결과를 hdr 로 되돌려 복사할 때.
		TextureHandle history[2];
		ResourceSetHandle taaSet[2];
		ResourceSetHandle historyPostSet[2];
		TemporalState temporal;
		// 피사계 심도 (docs/features/dof/dof-plan.html, RendererDof.cpp).
		// DOF 가 처음 켜질 때 만듦 (EnsureDofTargets, 1080p 약 12 MB).
		//   dofHalf         반해상도 RGBA16F: rgb = 4 픽셀 평균 (밝기 역가중), a = 부호 있는 CoC 반경 (전체 해상도 픽셀, 앞 음수)
		//   dofTile[0·1]    (w/16)×(h/16) RG16F: x = 앞 최대 반경, y = 뒤 최대 반경. [0] 줄인 것, [1] 이웃까지 넓힌 것
		//   dofNear·dofFar  반해상도 RGBA16F: 앞 필드 rgb + 덮임 알파, 뒤 필드 rgb + 가중치 합
		//   dofFocus        StructuredBuffer<float4> 원소 하나: x = 지금 초점 거리 S (지수 감쇠), y = 목표
		// 셋은 패스마다 (Layout_Dof*). 합성 셋은 post.temp 를 가리키므로 그 핸들이 바뀌면 다시 만듦 (dofCompositeTemp).
		TextureHandle dofHalf;
		TextureHandle dofTile[2];
		TextureHandle dofNear;
		TextureHandle dofFar;
		BufferHandle dofFocus;
		ResourceSetHandle dofFocusSet;
		ResourceSetHandle dofPrepareSet;
		ResourceSetHandle dofTileSets[2];
		ResourceSetHandle dofGatherSet;
		ResourceSetHandle dofCompositeSet;
		TextureHandle dofCompositeTemp;
		std::string dofName;
		bool dofFailed = false;
		DofViewState dof;
		bool HasDof() const { return dofGatherSet.IsValid(); }
		// 화면 공간 반사 (docs/features/puddle-water/puddle-water-plan.html, RendererSsr.cpp).
		// SSR 이 처음 켜질 때 만듦 (EnsureSsrTargets, 1080p 약 16 MB).
		//   ssrColor         RGBA16F 뷰 크기: rgb = 반사 색 (맞은 자리의 hdr), a = 신뢰도 (0 = 큐브맵 그대로).
		//                    디버그 뷰 24 면 진단 색임.
		//   ssrTraceSet      Layout_SsrTrace (깊이·G-buffer·hdr 를 가리킴)
		//   ssrCompositeSet  Layout_SsrComposite { b4, t44 }
		TextureHandle ssrColor;
		ResourceSetHandle ssrTraceSet;
		ResourceSetHandle ssrCompositeSet;
		bool ssrFailed = false;
		bool HasSsr() const { return ssrCompositeSet.IsValid(); }
		// 디퍼드 데칼 (docs/features/decal/decal-plan.html, RendererDecal.cpp).
		// 노멀·거칠기 데칼 (3단계) 은 데칼 전의 GB1·GB2.a 복사본을 읽음 —
		// 복사 타깃과 아래 목록의 뒤 두 셋은 처음 쓸 때 만듦 (EnsureDecalCopyTargets, 1080p 약 18.7 MB).
		//   decalSceneSet      Layout_DecalScene { t23 깊이, t26 GB1, t32 GB4, t33 흰색 }.
		//                      G-buffer 와 같이 만들고 같이 지움.
		//   decalCopySet       Layout_DecalCopy { t26 GB1, t27 GB2 }
		//   decalSceneCopySet  위 장면 셋의 t26·t33 을 복사본으로 바꾼 셋임.
		ResourceSetHandle decalSceneSet;
		TextureHandle decalNormalCopy;    // RGBA16F, GB1 그대로
		TextureHandle decalRoughCopy;     // R8_UNORM, GB2.a
		ResourceSetHandle decalCopySet;
		ResourceSetHandle decalSceneCopySet;
		bool decalCopyFailed = false;     // 만들기 실패 (G-buffer 를 다시 만들 때까지 색 드로우만)
		// 반사 프로브 캡처 뷰 (RendererReflectionProbe.cpp).
		// 참이면 지터·클러스터·프로브·SSAO·SSS·SSR·효과 패스·스키닝 메시를 뺌
		// (docs/features/puddle-water/reflection-probe-plan.html 4.4).
		bool probeCapture = false;
		bool tsrOutput = false;       // TSR 출력 뷰 (m_mainPost): 옛 TAA 를 돌리지 않음, 지터 없음
		bool borrowedDepth = false;   // depth 가 다른 뷰의 것 (지우지 않음)
		uint32_t width = 0;
		uint32_t height = 0;
		bool IsValid() const { return depth.IsValid() && hdr.IsValid() && hdrSet.IsValid(); }
		bool HasGBuffer() const { return gbufferSet.IsValid(); }   // 디퍼드로 그릴 수 있는가 (G-buffer 생성 실패면 포워드)
		bool HasSsao() const { return ssaoSet.IsValid() && ssaoBlurSet.IsValid(); }
	};
	// withColor: 최종 출력 텍스처도 만듦 (에디터의 씬 뷰·미리보기). 거짓이면 색은 백버퍼가 맡음 (게임 모드).
	// colorWidth·colorHeight: 색 텍스처 크기 (0 = 뷰 크기).
	// TSR 렌더 스케일 < 1 이면 메인 뷰는 렌더 크기, 색은 출력 크기.
	// 실패하면 만든 것을 모두 지우고 false.
	bool CreateViewTarget(ViewTarget& view, uint32_t width, uint32_t height, bool withColor, const char* name, uint32_t colorWidth = 0, uint32_t colorHeight = 0);
	void DestroyViewTarget(ViewTarget& view);
	// Layout_Temporal 셋 (b0, b4, t13 = input, t23 = view.depth, t7 = view.velocity, t24 = history, s6).
	// 속도 디버그·모션 블러·TAA.
	ResourceSetHandle CreateTemporalSet(const ViewTarget& view, TextureHandle input, TextureHandle history, const char* debugName);
	// 게임 모드(오프스크린이 아님): 출력 크기(SetOutputSize) × TSR 렌더 배율의 메인 뷰 타깃을 보장함.
	void EnsureGameTarget();
	// 필요한 것만 만듦 (needTemp → temp + 컴퓨트 블러 셋, needBloom → 축소 체인). 크기가 바뀌었으면 전부 버리고
	// 다시 만듦. hdr 는 컴퓨트 블러 셋이 가리킴. 실패하면 false (컴퓨트 셋만 실패하면 true — PS 블러로 감).
	bool EnsurePostScratch(PostScratch& scratch, TextureHandle hdr, uint32_t width, uint32_t height, bool needTemp, bool needBloom);
	void DestroyPostScratch(PostScratch& scratch);
	// view.hdr 가 ShaderResource 상태일 때 부르고, 끝나도 ShaderResource 상태임.
	// 효과가 없어도 깊이를 DepthRead 로 두고 TAA 히스토리 유효 여부를 갱신함.
	// capture 가 참이면 단계마다 썸네일을 그림 (CapturePostStage).
	void ApplyHdrEffects(RHI::CommandList& cmd, ViewTarget& view, bool capture);
	void EnsureStageThumbs(uint32_t hdrWidth, uint32_t hdrHeight);
	void DestroyStageThumbs();
	// 단계별 썸네일 번호 (kPostStageCount 칸). ApplyHdrEffects 의 패스 순서와 같음.
	enum PostStage : uint32_t
	{
		PostStage_Scene,
		PostStage_Taa,
		PostStage_Dof,
		PostStage_Motion,
		PostStage_Blur,
		PostStage_Bloom,
		PostStage_Final
	};
	void CapturePostStage(RHI::CommandList& cmd, uint32_t stage, const char* name, ResourceSetHandle hdrSet, uint32_t hdrWidth, uint32_t hdrHeight, bool skipGrade);
	PipelineHandle GetPostPipeline(bool additive);   // FP16 출력, 깊이 없음. additive = One/One 블렌드 (블룸 합성)
	// 컴퓨트 패스의 PSO (kComputePasses 표).
	// 처음 부를 때 만들고, 실패하면 빈 핸들을 기억해 매 프레임 다시 묻지 않음.
	// 블러: 빈 핸들이면 ApplyHdrEffects 가 PS 블러로 감.
	// 가중치: 빈 핸들이면 블러를 건너뜀 (두 경로 모두 가중치 버퍼를 읽음).
	ComputePipelineHandle GetComputePipeline(ComputePassId pass);
	// 가우시안 가중치를 m_blurWeights 에 씀 (컴퓨트). PostParams(b4)의 시그마·반경을 쓰므로 호출 전에 올려 둘 것.
	// 끝나면 버퍼는 ShaderResource 상태 (PS·CS 블러가 t20 으로 읽음).
	void DispatchBlurWeights(RHI::CommandList& cmd, ComputePipelineHandle pipeline, uint32_t radius);
	// 블러 한 방향을 컴퓨트로: input(SRV) → output(UAV).
	// 상태 전이(output → UnorderedAccess → ShaderResource)까지 함.
	// PostParams(b4)는 호출 전에 올려 둘 것.
	void DispatchBlurCompute(RHI::CommandList& cmd, ComputePipelineHandle pipeline, ResourceSetHandle set, TextureHandle output, uint32_t width, uint32_t height);
	void UploadPostParams(const PostParamsConstants& params);
	PipelineHandle GetTemporalPipeline(PassId pass);   // Layout_Temporal 풀스크린 패스의 PSO (FP16 출력 1장). m_temporalPipelines 캐시
	bool EnsureTaaTargets(ViewTarget& view);           // 히스토리 두 장과 셋. 실패하면 거짓 (그 프레임은 TAA 를 건너뜀)
	void DestroyTaaTargets(ViewTarget& view);
	bool TaaActive() const;                                                        // 이번 프레임에 TAA 를 돌리는가 (켜짐 + 디버그 뷰 아님)
	// ---- TSR (RendererTsr.cpp, docs/features/tsr/tsr-plan.html) ----
	bool TemporalActive() const;          // 지터·머리카락 디더·SSR 지터를 켜는가: TAA 또는 TSR 경로
	float EffectiveRenderScale() const;   // 메인 뷰의 렌더 배율 (디버그 뷰·TSR 을 못 쓰면 1)
	bool TsrWanted() const;               // 이번 프레임 메인 뷰가 TSR 경로인가 (TSR 모드 + TAA 켬, 또는 배율 < 1). 디버그 뷰는 아님
	void UpdateMainRenderScale();         // 배율이 바뀌었으면 메인 뷰를 그 크기로 다시 만듦 (Render 첫머리)
	void GetMainOutputSize(uint32_t& width, uint32_t& height) const;   // 메인 뷰의 출력 크기 (씬 뷰 또는 백버퍼)
	bool EnsureTsrTargets();              // 히스토리·메타·재구성 깊이·밝기·반응 텍스처와 셋, 출력 뷰 (m_mainPost). 실패하면 거짓 (옛 경로)
	void DestroyTsrTargets();
	void DestroyPostView();
	void CopyOpaqueForTsr(RHI::CommandList& cmd, ViewTarget& view);   // 효과 패스 직전 hdr → 불투명 사본 (반응 마스크)
	void RunTsr(RHI::CommandList& cmd);   // 준비 → 누적 (→ 출력 깊이). m_mainView → m_mainPost.hdr
	SamplerHandle GetMaterialSampler(SamplerPreset preset);   // 재질 샘플러 (TSR 이 도는 프레임은 밉 바이어스를 건 사본)
	ResourceSetHandle CreatePostSet(TextureHandle input, const char* debugName);   // Layout_Post 순서: b0, b4, t13, s6, t20
	// 이번 프레임의 환경 바인딩. Scene::environment 의 이름들을 ResolveEnvironment 가 핸들과 셰이더 파라미터로 바꿈.
	struct EnvironmentBinding
	{
		TextureHandle skybox;          // t9  (없으면 검은 큐브)
		TextureHandle irradiance;      // t10 (IBL 확산 조도. 없으면 반사 큐브 → 스카이박스 → 검은 큐브 순으로 대체)
		TextureHandle specular;        // t11 (IBL 반사 프리필터. 없으면 스카이박스 → 검은 큐브)
		TextureHandle brdfLut;         // t12 (없으면 흰색 2D, 셰이더는 해석적 근사를 씀)
		uint32_t specularMips = 1;     // t11 의 밉 수 — 거칠기 → 밉 매핑의 끝
		float irradianceLod = 0.0f;    // t10 을 읽을 밉. 진짜 조도 큐브면 0, 반사 큐브·스카이박스로 대체하면 끝에서 두 번째 밉(면당 2×2)
		bool hasEnvironment = false;   // 거짓이면 셰이더가 ambientColor 를 씀
		bool hasBrdfLut = false;
		float iblIntensity = 1.0f;
		DirectX::XMFLOAT3 iblTint = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
		float exposure = 1.0f;
		bool toneMapping = false;

		bool SameTextures(const EnvironmentBinding& other) const
		{
			return skybox == other.skybox && irradiance == other.irradiance && specular == other.specular && brdfLut == other.brdfLut;
		}
	};
	void ResolveEnvironment(const SceneEnvironment& environment);   // → m_environment
	// 프레임 셋(b0, b2, t8, s4, t9, s5, t10, t11, t12, b5, b6, t14, t15, t30, t31, t24, t43, t47)을
	// m_environment·비 차폐 맵·웅덩이 파동·반사 프로브 텍스처로 만듦.
	// 꽂힌 텍스처가 바뀔 때만 다시 만듦 (ResourceSet 은 값 객체).
	bool UpdateFrameSet();
	// b1: m_objects[object] 의 미리 계산한 행렬을 올림 (+ 스킨이면 b7).
	// withHistory = 속도용 지난 World·팔레트(b13)도 올림 —
	// 메인·미리보기 패스는 참, 그림자 패스는 거짓 (그림자는 속도를 쓰지 않음. prevWorld 는 world 로 채움).
	void UploadObjectConstants(uint32_t object, bool withHistory);
	// 방향광 단일 뷰 (CSM 끔).
	// follow = 카메라를 따라감 (ShadowSettings::singleFollowCamera), 아니면 월드 (0, 2, 0) 에 고정
	DirectX::XMMATRIX ComputeLightViewProj(const GpuLight& light, const Camera& camera, bool follow) const;
	// 스팟: 원뿔을 담는 정사각 원근 절두체. outTanHalfFov = tan(시야각 / 2) (텍셀의 월드 크기 계수를 구할 때 씀)
	DirectX::XMMATRIX ComputeSpotViewProj(const GpuLight& light, float& outTanHalfFov) const;
	// 포인트: 큐브 6면 중 face 번째 (+X, −X, +Y, −Y, +Z, −Z — D3D 큐브맵 면 순서).
	// 시야각은 PCF 여백만큼 90°보다 조금 넓음.
	DirectX::XMMATRIX ComputePointFaceViewProj(const GpuLight& light, uint32_t face) const;

	// 다중 광원 그림자. lights[i].shadowIndex 를 채우고 m_shadowViews 를 만듦
	// (Render 가 UploadPerFrameConstants 보다 먼저 부름).
	void BuildShadowViews(const Camera& camera, std::vector<GpuLight>& lights);
	// 이번 프레임에 그림자를 받을 지역광을 m_shadowOrder 에서 골라 granted 뒤에 붙이고 shadowFade 를 채움. 자리에서 밀려난 조명은
	// 다 사라질 때까지 자리를 지키고, 새 조명은 빈 자리가 난 뒤 서서히 나타남.
	void SelectLocalShadows(std::vector<GpuLight>& lights, std::vector<uint32_t>& granted);
	// 씬의 조명을 GPU 배치로 옮김 (방향 정규화, shadowIndex = −1) → m_gpuLights
	void BuildGpuLights(const Scene& scene);
	// 조명 구조체 버퍼(t15)와 b2 를 올림. 버퍼가 모자라면 두 배로 다시 만들고 프레임 셋을 다시 만들게 함.
	bool UploadLights(const Scene& scene);
	// 방향광 CSM: 카메라 절두체를 N 조각으로 나눠 조각마다 직교 뷰를 만듦 (경계 구 + 텍셀 스냅).
	// 첫 캐스케이드의 뷰 번호를 돌려줌 (실패 시 UINT32_MAX).
	uint32_t AddCascadeViews(const Camera& camera, const GpuLight& light, uint32_t lightIndex);
	// 새 뷰의 번호를 돌려줌. 자리가 없으면 UINT32_MAX.
	uint32_t AddShadowView(const DirectX::XMMATRIX& viewProj, uint32_t x, uint32_t y, uint32_t size, const DirectX::XMFLOAT4& params, uint32_t lightIndex, uint32_t atlas, DirectX::XMFLOAT2 depthRange);
	void UploadShadowConstants();   // b6 전체 + b5 단위 행렬. 그림자가 꺼진 프레임에도 부름 (D3D12 의 Dynamic CB 갱신 검사)

	const GpuMesh* GetOrCreateGpuMesh(const Mesh& mesh);
	const GpuMaterial* GetOrCreateGpuMaterial(const Material& material, const Scene* scene);
	// PSO 핸들은 "Desc 를 가르는 몇 비트"를 키로 여기서 한 번 더 캐시함 —
	// 드로우마다 Desc 전체를 복사·해시해 Device 캐시를 찾지 않음.
	// 셰이더 핫리로드(BuildPassDescs)가 비움.
	//   mirrored  월드 행렬의 행렬식이 음수(반사)인 오브젝트.
	//             감기 순서가 뒤집히므로 앞면 정의(frontCounterClockwise)를 반대로 둠.
	//   ocean     Gerstner 바다 드로우 (Pass_Ocean·Pass_GBufferOcean 에서 시작, 키 비트 12).
	//             스킨 정점 포맷이면 무시함.
	//   lodFade   메시 LOD 크로스페이드 변형 (인스턴스 변형에만, 키 비트 14).
	PipelineHandle GetPipelineFor(const Material& material, VertexFormat vertexFormat, bool mirrored = false, bool ocean = false, bool instanced = false, bool lodFade = false);
	// alphaTest: 알파 테스트 변형 (Pass_ShadowAlpha·Pass_ShadowAlphaSkin, 키 비트 10).
	// 컷아웃 재질이나 디졸브 중인 오브젝트.
	// noBias: 깊이 바이어스 없는 변형 (키 비트 11) — 비 차폐 맵.
	// 그림자의 기울기 바이어스는 위에서 본 경사 지붕을 수십 cm 아래로 밀어냄.
	PipelineHandle GetShadowPipelineFor(const Material& material, VertexFormat vertexFormat, bool mirrored = false, bool alphaTest = false, bool noBias = false, bool instanced = false);
	PipelineHandle GetSkyPipeline();   // 정점 속성 0개, 깊이 LessEqual + 쓰기 끔, 컬링 없음
	PipelineHandle GetTonemapPipeline();
	SamplerHandle GetSampler(SamplerPreset preset) const;
	static SamplerDesc PresetSamplerDesc(uint32_t preset);   // 프리셋 샘플러의 Desc (CreateSamplers·밉 바이어스 사본이 같이 씀)

private:
	RHI::Device* m_device = nullptr;

	ShaderHandle m_shaders[Shader_Count];
	BufferHandle m_perFrameCB;
	BufferHandle m_perObjectCB;
	BufferHandle m_skinCB;                            // b7 Skin (스키닝 조인트 팔레트). 스키닝 드로우마다 올림
	BufferHandle m_prevSkinCB;                        // b13 PrevSkin (지난 프레임 팔레트). 메인·미리보기의 스키닝 드로우마다 올림
	std::vector<DirectX::XMFLOAT4X4> m_skinScratch;   // 전치한 팔레트를 만드는 임시 배열 (kMaxSkinJoints)
	BufferHandle m_lightCB;                           // b2 Lights (주변광, 조명 수)
	BufferHandle m_lightBuffer;                       // t15 조명 구조체 버퍼 (GpuLight × m_lightCapacity). Dynamic
	uint32_t m_lightCapacity = 0;                     // 원소 수. 모자라면 두 배로 다시 만듦
	std::vector<GpuLight> m_gpuLights;                // 이번 프레임에 올릴 조명 (BuildGpuLights)
	BufferHandle m_postParamsCB;                      // b4 PostParams
	// 블러 가우시안 가중치 (float × (kMaxBlurRadius + 1), w[i] = exp(−i²/2σ²), i ≥ 0 반쪽만). 컴퓨트 패스가 블러마다
	// 쓰고 PS·CS 블러가 t20 으로 읽음 — 두 경로가 같은 가중치를 읽음 (각자 계산하던 때는 D3D11 에서 최하위 비트가 달랐음).
	// 모든 후처리 셋이 t20 에 꽂으므로 프레임마다 처음에 ShaderResource 로 전이함 (버퍼 상태는 프레임 끝에 Common).
	BufferHandle m_blurWeights;
	ResourceSetHandle m_blurWeightsSet;   // Layout_BlurWeights: b4, u0 = m_blurWeights
	BufferHandle m_shadowPassCB;          // b5 ShadowPass (뷰마다 올림)
	BufferHandle m_shadowsCB;             // b6 Shadows (프레임에 한 번)

	// 갱신 빈도별 레이아웃 (LayoutId 순서). 선언 사본(m_layoutDescs)은 패스별 바인딩 대조가 씀.
	//   Layout_Frame        b0 (VS|PS), b2 (PS), t8 그림자 맵, s4 비교 샘플러,
	//                       t9 스카이박스, s5, t10~t12 IBL (모두 PS),
	//                       b5 그림자 패스 행렬 (VS), b6 그림자 뷰 배열 (PS),
	//                       t14 CSM, t15 조명 구조체 버퍼, t30·t31 클러스터 (모두 PS),
	//                       t24 비 차폐 맵 (VS|PS), t43 웅덩이 파동 (PS), t47 반사 프로브 (PS)
	//   Layout_Object       b1 (VS|PS), b7 스킨 팔레트, b13 지난 팔레트 (모두 VS),
	//                       b9 바다 (VS|PS), t21 인스턴스 행렬 (VS)
	//   Layout_Material     b3 (VS|PS), t0 알베도, t1 노멀, t2 금속성/거칠기, t3 AO,
	//                       t4 발광, t5 반사 세기, t6 반사 색, t16~t18 클리어코트,
	//                       t19 투과, t20 디졸브 노이즈, t33~t37 캐릭터 재질, s0 (모두 PS)
	//   Layout_Post         b0, b4, t13, s6, t20 가중치 (모두 PS)
	//   Layout_BlurCompute  b4, t13 입력, u0 출력, t20 가중치 (모두 CS)
	//   Layout_BlurWeights  b4, u0 가중치 버퍼 (모두 CS)
	// 나머지 (파티클·G-buffer·SSAO·시간·클러스터 비닝·UI) 는 CreateLayouts 에 적음.
	// 모두 Layout_Count = 41 개임. 나머지 중 일부는 아래와 같음:
	//   Layout_Outline       2단계 외곽선
	//   Layout_InstanceCull  4단계 GPU 컬링
	//   Layout_Dof*          다섯 개, 피사계 심도
	//   Layout_Ssr*          둘, 화면 공간 반사
	//   Layout_RainWave*     둘, 웅덩이 파동
	//   Layout_Probe*        둘, 반사 프로브
	BindingLayoutHandle m_layouts[Layout_Count];
	BindingLayoutDesc m_layoutDescs[Layout_Count];
	ResourceSetHandle m_frameSet;
	ResourceSetHandle m_objectSet;

	// 패스별 PSO Desc 의 고정 부분 (BuildPassDescs 가 표에서 채움).
	// 설정·재질에 따라 달라지는 필드는 Get*Pipeline 이 덮어씀.
	//   Pass_Main         셰이더·레이아웃 { 프레임, 오브젝트, 재질 }
	//   Pass_Shadow       VS만, RTV 0개, DSV D32_FLOAT, 깊이 바이어스
	//   Pass_ShadowAlpha  Pass_Shadow + 알파 테스트 PS, 레이아웃 { 프레임, 오브젝트, 재질 }
	//                     (컷아웃 재질·디졸브 중인 오브젝트)
	//   Pass_Sky          프레임 레이아웃 하나만 씀
	//   Pass_Tonemap      풀스크린 삼각형, 깊이 없음
	//   Pass_Post         블러·블룸 (톤 패스와 같은 모양, PS 만 다름). RTV 는 FP16
	PipelineStateDesc m_passDesc[Pass_Count];
	PipelineStateDesc m_postAddDesc;   // Pass_Post + 가산 블렌드
	// PSO 핸들 캐시 (작은 키 → 핸들). 키는 Get*PipelineFor 가 만듦.
	std::unordered_map<uint32_t, PipelineHandle> m_mainPipelines;
	std::unordered_map<uint32_t, PipelineHandle> m_shadowPipelines;
	std::unordered_map<uint32_t, PipelineHandle> m_gbufferPipelines;   // GetGBufferPipelineFor (키는 메인과 같은 모양)
	PipelineHandle m_deferredLightPipeline;
	PipelineHandle m_deferredLightHairPipeline;
	PipelineHandle m_ssrCompositePipelines[2];   // SSR 합성: [0] hdr 가산, [1] 덮어쓰기 (디버그 뷰 24)
	PipelineHandle m_ssaoPipelines[2];   // [blur]
	PipelineHandle m_sssPipelines[4];    // [0] 라이팅 SSS 변형, [1] 가로, [2] 세로, [3] 라이팅 SSS + 머리카락 변형

	// ---- 클러스터 (3b) ----
	static constexpr uint32_t kInitialClusterLightRefs = 16384;   // t31 처음 원소 수 (64KB)
	// 상한 (4MB). 넘치면 버리고 Stats::clusterOverflow.
	// 버퍼는 필요한 만큼만 두 배씩 키우고 업로드도 실제 개수만큼이라,
	// 상한을 올려도 실제 쌍이 적은 씬의 비용은 그대로임.
	// 262,144 에서는 Intel Sponza 촛불 1만 개(range 2 m)가 시점에 따라 약 46~49만 쌍이라 넘쳤음 (2026-11-21)
	static constexpr uint32_t kMaxClusterLightRefs = 1048576;
	static constexpr uint32_t kClusterViews = 2;   // 0 메인, 1 카메라 미리보기
	BufferHandle m_clusterGridBuffer;              // t30 Dynamic, uint2 × kClusterCount
	BufferHandle m_clusterIndexBuffer;             // t31 Dynamic, uint × m_clusterIndexCapacity
	uint32_t m_clusterIndexCapacity = 0;
	std::vector<uint32_t> m_clusterGridScratch[kClusterViews];    // (시작, 개수) 쌍을 펼친 것 — 길이 2 × kClusterCount
	std::vector<uint32_t> m_clusterIndexScratch[kClusterViews];   // 조명 번호 목록
	bool m_clusterBuilt[kClusterViews] = {};                      // 이번 프레임에 그 뷰를 비닝했는가
	// GPU 비닝 (RendererClusterBin.cpp). t30·t31 은 CPU 경로와 다른 Default + UAV 버퍼 두 개 —
	// 프레임 셋이 경로에 따라 둘 중 하나를 꽂음 (m_frameSetClusterGpu).
	// t31 은 처음부터 상한 크기 (GPU 는 개수를 세기 전에 버퍼가 있어야 함).
	BufferHandle m_clusterBinCB[kClusterViews];   // b13 Dynamic, 뷰마다
	BufferHandle m_lightBoundsBuffer;             // t7 Dynamic, float4 × m_clusterGpuLightCapacity (월드 경계 구)
	BufferHandle m_clusterViewBounds;             // u0 Default, float4 × 용량 (뷰 공간 경계 구)
	BufferHandle m_clusterTileCounts;             // u1 Default, uint × kClusterTileCount
	BufferHandle m_clusterTileMasks;              // u2 Default, uint × kClusterTileCount × ⌈용량 / 32⌉ (타일마다 고정 구간의 비트마스크)
	BufferHandle m_clusterGridGpu;                // u3 / t30 Default, uint2 × kClusterCount
	BufferHandle m_clusterIndexGpu;               // u4 / t31 Default, uint × kMaxClusterLightRefs
	BufferHandle m_clusterStatsBuffer;            // u5 Default, uint × kClusterStatCount
	// 통계 리드백 링. kFrameCount 보다 넉넉히 둠 —
	// D3D11 은 드라이버가 몇 프레임을 쌓아 두므로 2 프레임 전 복사가 아직 안 끝났을 수 있음.
	// 읽지 못한 슬롯은 덮어쓰지 않아 (그 프레임은 복사를 건너뜀), 읽은 값은 항상 한 프레임의 온전한 통계임.
	static constexpr uint32_t kClusterStatsSlots = 4;
	BufferHandle m_clusterStatsReadback[kClusterStatsSlots];     // Staging
	bool m_clusterStatsPending[kClusterStatsSlots] = {};         // 그 슬롯에 아직 읽지 않은 복사가 있음
	uint32_t m_clusterStatsCursor = 0;                           // 다음에 복사할 슬롯 (메인 뷰 디스패치마다 하나씩)
	uint64_t m_clusterStatsCopyFrame[kClusterStatsSlots] = {};   // 그 슬롯에 복사한 GPU 비닝 프레임 번호
	uint64_t m_clusterBinFrame = 0;                              // GPU 비닝을 한 프레임 수 (ReadGpuClusterStats 가 셈)
	static constexpr uint32_t kClusterStatValues = 8;            // = ShaderConstants.h 의 kClusterStatCount (RendererClusterBin.cpp 가 static_assert)
	uint32_t m_clusterGpuStats[kClusterStatValues] = {};         // 마지막으로 읽은 통계 (읽지 못한 프레임에도 이 값을 보여 줌)
	ResourceSetHandle m_clusterBinSet[kClusterViews];
	uint32_t m_clusterGpuLightCapacity = 0;               // 위 용량 버퍼들을 만든 조명 수 (= 그때의 m_lightCapacity)
	bool m_clusterGpuFailed = false;                      // 버퍼 생성 실패 — 다시 시도하지 않고 CPU 경로
	bool m_clusterGpuThisFrame = false;                   // 이번 프레임 GPU 경로
	bool m_frameSetClusterGpu = false;                    // 프레임 셋 t30·t31 이 GPU 버퍼를 꽂고 있음
	std::vector<DirectX::XMFLOAT4> m_lightBounds;         // 조명마다의 경계 구 (ComputeLightBounds, 이번 프레임)
	std::vector<uint8_t> m_lightVisible;                  // 3a: 메인 카메라 절두체 안 (방향광은 항상 1)
	std::vector<uint32_t> m_shadowOrder;                  // 3a: 그림자 후보 조명 번호, 점수 높은 순
	std::unordered_map<uint32_t, float> m_shadowFade;     // 3a: 지금 그림자 자리를 가진 지역광 (씬 조명 번호 → 페이드 진행도 0..1). 점수 가산점도 이것으로 판정
	std::vector<uint8_t> m_shadowWasVisible;              // 3a: 지난 프레임에 화면에 보였는가 (씬 조명 번호). 막 화면에 들어온 조명은 페이드하지 않음
	bool m_shadowFadeSnap = true;                         // 다음 프레임은 페이드 없이 바로 (첫 프레임·씬 교체·카메라 컷)
	std::vector<uint32_t> m_lightSceneIndex;              // 정렬 뒤 m_gpuLights[i] 가 씬의 몇 번째 조명이었는지

	// ---- SSAO (5단계) ----
	BufferHandle m_ssaoCB;                         // b12 Dynamic (SsaoConstants)
	std::vector<DirectX::XMFLOAT4> m_ssaoKernel;   // 반구 커널 (sampleCount 개). 샘플 수가 바뀔 때만 다시 만듦 (시드 고정이라 결정적)
	SsaoSettings m_ssaoSettings;                   // 이번 프레임 (씬 환경에서 복사)

	// ---- 피부 SSS ----
	BufferHandle m_sssCB;                          // b4 Dynamic (SssConstants). 가로·세로 패스마다 올림
	BufferHandle m_dofCB;                          // b4 Dynamic (DofConstants). 피사계 심도 패스마다 올림 (RendererDof.cpp)
	BufferHandle m_ssrCB;                          // b4 Dynamic (SsrConstants). SSR 뷰마다 한 번 (RendererSsr.cpp)
	uint32_t m_ssrFrame = 0;                       // SSR 지터 씨앗 (TAA 가 켜진 프레임만 셈)
	// 메인 뷰 초점 버퍼 리드백 (통계·자동 검증 로그 dofFocus=). 링 슬롯마다 Staging 하나 — 클러스터 통계와 같은 방식
	static constexpr uint32_t kDofReadbackSlots = 4;
	BufferHandle m_dofReadback[kDofReadbackSlots];
	bool m_dofReadbackPending[kDofReadbackSlots] = {};
	uint64_t m_dofReadbackFrame[kDofReadbackSlots] = {};
	uint32_t m_dofReadbackCursor = 0;
	uint64_t m_dofFrame = 0;
	float m_dofFocusGpu = 0.0f;
	std::vector<DirectX::XMFLOAT4> m_sssKernel;    // 피부 프로필 커널 (sssSamples 개). 표본 수가 바뀔 때만 다시 만듦
	bool m_drawListHasSkin = false;                // 그리기 목록에 디퍼드로 그리는 피부 재질이 있는가 (RebuildDrawList 가 셈, 캐시 프레임은 그대로)
	bool m_drawListHasHair = false;                // 그리기 목록에 디퍼드로 그리는 머리카락 재질이 있는가 — 라이팅 머리카락 변형을 쓸지 (stage5-plan 3.7)
	PipelineHandle m_skyPipeline;
	PipelineHandle m_debugLinePipeline;
	PipelineHandle m_particlePipeline;
	PipelineHandle m_trailPipeline;
	PipelineHandle m_lightningPipeline;
	BufferHandle m_particleCollisionCB;                     // Dynamic b9 (ParticleCollisionConstants). 뷰마다의 충돌 셋이 가리킴
	BufferHandle m_particleSortViewCB[kMaxParticleViews];   // Dynamic b10, 뷰마다 (알파 이미터가 있는 프레임에 올림)
	struct ParticleSortStep
	{
		BufferHandle constants;   // Default b11 (ParticleSortStepConstants), 초기 데이터로 만들고 바꾸지 않음
		ResourceSetHandle set;    // Layout_ParticleSortStep
	};
	std::vector<ParticleSortStep> m_particleSortSteps;   // k = 2, 4, … 마다 j = k/2 … 1 순서. 큰 N 은 작은 N 의 단계 목록을 앞에 그대로 가짐
	uint32_t m_particleSortStepCount = 0;                // m_particleSortSteps 가 정렬할 수 있는 최대 길이

	// 이미터 하나의 GPU 상태. 키 = 오브젝트 ID × 16 + 그 오브젝트 안에서 몇 번째 이미터인지
	// (undo·씬 로드가 오브젝트를 다시 만들어도 ID 가 같으면 이어서 씀).
	// 이번 프레임에 보이지 않은 키는 UpdateParticleEmitters 가 지움.
	struct GpuEmitter
	{
		BufferHandle particles;          // Default, SRV + UAV, stride kParticleStride, capacity 개
		BufferHandle deadList;           // UAV, uint × capacity (비어 있는 슬롯 번호)
		BufferHandle aliveLists[2];      // SRV + UAV, uint × capacity. 프레임마다 입력·출력이 바뀜
		BufferHandle counters;           // UAV, uint × kParticleCounterCount
		BufferHandle args;               // Raw + UAV + IndirectArgs, kParticleArgsSize 바이트
		BufferHandle constants;          // Dynamic b8 (ParticleEmitterConstants)
		ResourceSetHandle simSets[2];    // Layout_ParticleSim: b8, u0~u5. [p] = 입력 aliveLists[p], 출력 aliveLists[1 - p]
		ResourceSetHandle stepSets[2];   // Layout_ParticleStep: simSets 에서 u5 (인자 버퍼) 만 뺀 것 — 간접 디스패치용
		ResourceSetHandle drawSets[2];   // Layout_ParticleDraw: b8, t21, t22 = aliveLists[1 - p] (그 프레임의 출력)
		// 알파 이미터 (blendMode 1) 만: 뷰마다 정렬 결과. 길이 = ParticleSortCount(capacity)
		BufferHandle sortKeys[kMaxParticleViews];              // UAV, float
		BufferHandle sortIndices[kMaxParticleViews];           // SRV + UAV, uint. 그리기 셋의 t22
		ResourceSetHandle sortSets[kMaxParticleViews][2];      // Layout_ParticleSort. [뷰][parity] (t22 입력 = 그 프레임의 출력 생존 목록)
		ResourceSetHandle drawSortedSets[kMaxParticleViews];   // Layout_ParticleDraw, t22 = sortIndices[뷰]
		bool sorted = false;                                   // 이번 프레임에 정렬해서 그림 (blendMode 1 이고 정렬 리소스가 있음)
		uint32_t capacity = 0;
		uint32_t parity = 0;       // 이번 프레임에 쓸 simSets / drawSets 번호
		uint32_t spawnCount = 0;   // 이번 프레임에 원하는 생성 수 (Emit 디스패치 크기)
		uint32_t seed = 0;         // 프레임마다 1 씩
		float spawnCarry = 0.0f;   // 정수로 떨어지지 않은 생성 수 (다음 프레임으로 넘김)
		// 쉬는 이미터 판정 (particle-idle-skip-plan 2.1).
		// drainLeft = 버퍼에 있을 수 있는 입자가 모두 죽기까지 남은 시간의 상한 (초).
		// SimulateParticles 가 Sim 을 기록한 프레임에만 줄이고 채움 (GPU 나이가 실제로 늘어나는 프레임).
		// 0 이고 낼 입자가 없으면 쉼.
		float drainLeft = 0.0f;
		float stepDt = 0.0f;          // 이번 프레임 b8 의 deltaTime (UpdateParticleEmitters 가 적음)
		float spawnLifetime = 0.0f;   // 이번 프레임 b8 의 lifetime — 이번에 태어나는 입자의 수명 상한
		bool needsReset = true;
		uint64_t lastSeenFrame = 0;
	};
	struct FrameEmitter
	{
		uint64_t key = 0;
		const ParticleEmitter* emitter = nullptr;   // 이번 프레임 동안만 유효 (씬이 소유)
		DirectX::XMFLOAT3 position = {};
		DirectX::XMFLOAT3 direction = {};
	};
	std::unordered_map<uint64_t, GpuEmitter> m_gpuEmitters;
	std::vector<FrameEmitter> m_frameEmitters;   // BuildDrawList 가 채움
	std::vector<uint64_t> m_activeEmitterKeys;   // 이번 프레임에 시뮬레이션·그리기할 키 (UpdateParticleEmitters 가 채움)
	float m_lastParticleTime = -1.0f;
	float m_effectDt = 0.0f;   // 이번 프레임 효과 시간 (Render 앞의 ComputeEffectDt 가 구함 — 파티클·궤적·낙뢰가 같이 씀)

	// 검 궤적. 키 = 오브젝트 ID × 16 + 그 오브젝트 안에서 몇 번째 TrailRenderer 인지 (이미터와 같은 규칙).
	struct TrailSample   // 기록한 원본 단면 (보간 전)
	{
		DirectX::XMFLOAT3 a;
		DirectX::XMFLOAT3 b;
		double time = 0.0;          // 궤적 시계 (m_trailTime)
		float birth = 0.0f;         // 줄무늬 좌표 (띠 안 상대 시각 + 띠 씨앗)
		bool startsStrip = false;   // 새 띠의 첫 단면 (앞 단면과 잇지 않음)
	};
	struct TrailState
	{
		std::vector<TrailSample> samples;   // 오래된 것부터
		bool wasEmitting = false;
		double stripStart = 0.0;            // 지금 띠의 첫 단면 시각
		float stripSeed = 0.0f;             // 지금 띠의 줄무늬 씨앗 (띠마다 달라 스윙마다 무늬가 다름)
		uint32_t stripCounter = 0;
		BufferHandle sections;              // Dynamic 구조체 버퍼 (TrailSection × capacity)
		BufferHandle constants;             // Dynamic b8 (TrailConstants)
		ResourceSetHandle set;              // Layout_Trail
		uint32_t capacity = 0;
		uint32_t sectionCount = 0;          // 이번 프레임에 올린 단면 수
		uint64_t lastSeenFrame = 0;
	};
	struct FrameTrail
	{
		uint64_t key = 0;
		const TrailRenderer* trail = nullptr;   // 이번 프레임 동안만 유효 (씬이 소유)
		DirectX::XMFLOAT3 a = {};               // 칼날 밑동·끝 (월드)
		DirectX::XMFLOAT3 b = {};
	};
	std::unordered_map<uint64_t, TrailState> m_trails;
	std::vector<FrameTrail> m_frameTrails;        // BuildDrawList 가 채움
	std::vector<uint64_t> m_activeTrailKeys;      // 이번 프레임에 그릴 궤적 (UpdateTrails 가 채움)
	std::vector<TrailSection> m_trailScratch;     // 보간 결과 (궤적마다 다시 씀)
	double m_trailTime = 0.0;                     // 궤적 시계 = 효과 시간 dt 의 합 (--particle-step 이면 결정적)
	// 낙뢰. 키 = 오브젝트 ID × 16 + 그 오브젝트 안에서 몇 번째 Lightning 인지 (이미터·궤적과 같은 규칙).
	struct LightningState
	{
		LightningParams params;               // 지난 UpdateLightning 이 복사한 값 (다음 프레임 앞 AdvanceLightning 이 씀 — 컴포넌트 포인터는 그때 무효일 수 있음)
		DirectX::XMFLOAT3 target = {};        // 오브젝트 위치 (월드, 지난 프레임에 모은 위치)
		DirectX::XMFLOAT3 strikeTarget = {};  // 이번 낙뢰의 실제 낙하 지점 (target + targetSpread 안 무작위 수평 오프셋, 낙뢰 시작 때 정함)
		bool initialized = false;             // 첫 낙뢰 대기를 정했는가
		int lastSerial = 0;                   // 지난번 본 strikeSerial
		double nextStrike = 0.0;              // 자동 낙뢰 시각 (번개 시계)
		uint32_t strikeIndex = 0;             // 지금까지 친 낙뢰 수 (모양·간격 난수의 번호)
		bool active = false;                  // 낙뢰 진행 중
		double strikeStart = 0.0;             // 이번 낙뢰 시작 시각
		uint32_t strokeCount = 0;             // 이번 낙뢰의 뇌격 수
		float strokeTimes[8] = {};            // 뇌격 시작 (낙뢰 시작 기준 초)
		float strokePeaks[8] = {};            // 뇌격 세기
		float duration = 0.0f;                // 잔광까지 끝나는 시각 (낙뢰 시작 기준 초)
		std::vector<LightningPoint> points;   // 이번 낙뢰의 모양 (본줄기 + 가지)
		uint32_t lightAnchors = 0;            // 지금은 쓰지 않음 (본줄기 점 수는 mainCount)
		uint32_t mainCount = 0;               // 본줄기 점 수
		bool pointsDirty = false;             // 버퍼에 다시 올려야 함
		float curve = 0.0f;                   // 이번 프레임 곡선 값
		float reveal = 0.0f;                  // 이번 프레임 선도 진행도
		float branchFade = 1.0f;              // 이번 프레임 가지 배율
		BufferHandle pointBuffer;             // Dynamic 구조체 버퍼 (LightningPoint × capacity)
		BufferHandle constants;               // Dynamic b8 (LightningConstants)
		ResourceSetHandle set;                // Layout_Trail
		uint32_t capacity = 0;
		uint32_t uploadedCount = 0;           // 버퍼에 든 점 수
		uint64_t lastSeenFrame = 0;
	};
	struct FrameLightning
	{
		uint64_t key = 0;
		const Lightning* lightning = nullptr;   // 이번 프레임 동안만 유효 (씬이 소유)
		DirectX::XMFLOAT3 target = {};          // 낙하 지점 (월드)
	};
	std::unordered_map<uint64_t, LightningState> m_lightning;
	std::vector<FrameLightning> m_frameLightning;   // BuildDrawList 가 채움
	std::vector<uint64_t> m_activeLightningKeys;    // 이번 프레임에 그릴 번개 (UpdateLightning 이 채움)
	std::vector<GpuLight> m_lightningLights;        // AdvanceLightning 이 만든 임시 점광원 (BuildGpuLights 가 씬 조명 뒤에 덧붙임)
	float m_lightningFlash = 0.0f;                  // 전역 번쩍임 값 f (AdvanceLightning, 0 = 없음)
	float m_lightningFlashAmbient = 1.0f;           // IBL 세기·앰비언트 배율 (번쩍임이 없으면 1)
	float m_lightningFlashSky = 0.0f;               // b0 outputParams.w = 하늘 배율 − 1 (번쩍임이 없으면 0)
	double m_lightningTime = 0.0;                   // 번개 시계 = 효과 시간 dt 의 합
	// 바다: 이번 프레임의 첫 번째 바다 (CollectOcean) 와 b9.
	// 지난 위상은 time − dt 가 아니라 지난 프레임에 실제로 쓴 시간으로 만듦.
	struct FrameOcean
	{
		bool active = false;
		uint64_t objectId = 0;
		int waveCount = 0;
		OceanWave waves[Ocean::kMaxWaves];
		DirectX::XMFLOAT3 origin = {};   // 바다 오브젝트 월드 원점 (감쇠 기준)
		float fadeStart = 0.0f;          // 거리 감쇠 (Ocean::fadeStart·fadeEnd)
		float fadeEnd = 0.0f;
	};
	FrameOcean m_frameOcean;
	BufferHandle m_oceanCB;                           // b9 Dynamic (OceanConstants). 프레임에 한 번
	double m_oceanPrevTime = 0.0;                     // 지난 프레임에 바다가 쓴 시간 (초)
	uint64_t m_oceanPrevObject = 0;                   // 그 바다 오브젝트 id. 다르면 (바다가 바뀜) 지난 위상 = 이번 위상
	bool m_oceanHasPrev = false;                      // ResetTemporalHistory·바다가 없는 프레임에서 거짓
	bool m_oceanExtraWarned = false;                  // 두 번째 바다 경고 (한 번만)
	// 비: 이번 프레임의 첫 번째 Rain (PrepareRain). b0 칸 (rainParams …) 과 b8 값을 여기서 만들어 둠.
	struct FrameRain
	{
		bool active = false;
		bool drawRain = false;             // 빗줄기·튐을 그림 (세기 > 0)
		uint64_t objectId = 0;
		DirectX::XMFLOAT4 rainParams = {};   // b0 (ShaderConstants.h 의 PerFrameConstants 와 같은 뜻)
		DirectX::XMFLOAT4 rainMapXZ = {};
		DirectX::XMFLOAT4 rainMapY = {};
		DirectX::XMFLOAT4 rainSurface = {};
		DirectX::XMFLOAT4 rainRipple = {};
		DirectX::XMFLOAT4 rainShelter = {};
		DirectX::XMFLOAT4X4 mapViewProj = {};   // 차폐 맵 직교 viewProj (행 우선, 올릴 때 전치)
		DirectX::XMFLOAT3 mapCenter = {};       // 컬링 상자 중심 (맵 가운데, 높이는 범위 가운데)
		DirectX::XMFLOAT3 mapHalfExtent = {};
		RainConstants constants = {};           // b8
	};
	FrameRain m_frameRain;
	BufferHandle m_rainCB;                 // b8 Dynamic (RainConstants). 비가 있는 프레임에 한 번
	ResourceSetHandle m_rainSet;           // Layout_Rain { b8, t0 튐 플립북, s0 }
	// 웅덩이 파동 (RendererRainWaves.cpp). 높이 세 장을 돌려 씀.
	// 걸음마다 h[n−1] = m_waveHeights[(m_waveCurrent + 2) % 3], h[n] = m_waveHeights[m_waveCurrent],
	// h[n+1] → m_waveHeights[(m_waveCurrent + 1) % 3].
	// 리소스 셋은 m_waveCurrent 별로 미리 만들어 둠.
	struct FrameWave
	{
		bool active = false;                 // 이번 프레임 b0 rainWave 가 유효 (기울기 텍스처를 한 번이라도 씀)
		float strength = 0.0f;               // b0 rainWave.w (Rain::waveStrength)
		uint32_t steps = 0;                  // 이번 프레임 걸음 수 (0~4)
		int32_t shiftX = 0;                  // 첫 걸음에 밀어 읽을 칸
		int32_t shiftZ = 0;
		bool clear = false;                  // 첫 걸음이 이전 높이를 0 으로 봄 (초기화)
		RainWaveConstants constants = {};    // b4 (첫 걸음 값. 다음 걸음은 shift = 0, 디딤 깊이 뺌)
		uint32_t stompCount = 0;             // constants.feet 앞쪽 몇 개가 첫 걸음에만 디딤을 더 깎는가
		float stompDepth[kMaxRainWaveFeet] = {};
	};
	FrameWave m_frameWave;
	TextureHandle m_waveHeights[3];        // R32F 높이 (m), SRV + UAV
	TextureHandle m_waveSlope;             // RGBA16F 기울기·높이 (프레임 셋 t43). 핸들은 해상도가 바뀔 때만 바뀜
	ResourceSetHandle m_waveSimSets[3];    // Layout_RainWaveSim, m_waveCurrent = i 일 때 { b0, b4, h[i], h[(i+2)%3], u0 = h[(i+1)%3] }
	ResourceSetHandle m_waveSlopeSets[3];  // Layout_RainWaveSlope, 최신 높이 = h[i]
	BufferHandle m_waveCB;                 // b4 Dynamic (RainWaveConstants). 걸음마다
	uint32_t m_waveResolution = 0;         // 지금 텍스처 해상도 (0 = 없음)
	bool m_waveFailed = false;             // 텍스처·셋 생성 실패 (다시 시도하지 않음)
	uint32_t m_waveCurrent = 0;            // 최신 높이 h[n] 의 번호
	bool m_waveHasState = false;           // 높이 텍스처에 유효한 상태가 있음 (거짓이면 다음 걸음은 0 에서 시작)
	int32_t m_wavePendingShiftX = 0;       // 지금 h[n] 텍스처가 쓰인 뒤 격자가 옮겨진 칸 — 다음 걸음이 그 텍스처를 h[n−1] 로 읽을 때 밀어 읽음
	int32_t m_wavePendingShiftZ = 0;
	float m_waveGridMinX = 0.0f;           // 지금 높이 텍스처의 격자 최소 모서리 (월드 xz). b0 rainWave 가 이 값을 씀
	float m_waveGridMinZ = 0.0f;
	float m_waveGridSize = 0.0f;           // 격자 한 변 (m)

	// ---- 로컬 리플렉션 프로브 (RendererReflectionProbe.cpp) ----
	struct ProbeState
	{
		const void* component = nullptr;          // 이 프로브의 ReflectionProbe (씬을 다시 열면 바뀜 → 다시 찍음)
		uint32_t slot = 0;                        // 배열의 큐브 번호
		DirectX::XMFLOAT3 capturedPosition = {};  // 찍은 자리 (옮기면 다시 찍음)
		uint32_t capturedRequest = 0;             // 찍을 때의 captureRequest (Recapture 버튼)
		bool captured = false;
		uint64_t seenFrame = 0;                   // 마지막으로 씬에서 본 프레임 (사라진 프로브의 칸을 돌려받음)
	};
	std::unordered_map<uint64_t, ProbeState> m_probeStates;   // 오브젝트 ID → 상태
	struct FrameProbes
	{
		uint32_t count = 0;                                              // b0 에 올린 프로브 수 (찍힌 것만)
		DirectX::XMFLOAT4 data[3 * kMaxReflectionProbes] = {};           // b0 probeData
		uint64_t captureId = 0;                                          // 이번 프레임에 찍을 프로브 (0 = 없음)
		DirectX::XMFLOAT3 capturePosition = {};
		uint32_t captureSlot = 0;
		uint32_t captureRequest = 0;
		const void* captureComponent = nullptr;
	};
	FrameProbes m_frameProbes;
	ViewTarget m_probeView;                         // 캡처 뷰 (kProbeResolution², 처음 찍을 때 만듦, probeCapture = 참)
	TextureHandle m_probeRadiance;                  // 원본 큐브 (RGBA16F, 밉 kProbeMips, SRV + UAV)
	TextureHandle m_probeArray;                     // 프로브 큐브 배열 (프레임 셋 t47, SRV + UAV)
	TextureHandle m_probeEmptyArray;                // 1² 검은 큐브 배열 (프로브가 없을 때 t47)
	ResourceSetHandle m_probeCopySets[kProbeMips];       // Layout_ProbeCopy, 밉마다 (u0 = 원본 큐브의 그 밉)
	ResourceSetHandle m_probePrefilterSets[kProbeMips];  // Layout_ProbePrefilter, 밉마다 (u0 = 배열의 그 밉)
	BufferHandle m_probeCB;                         // b4 Dynamic (ProbeConstants). 디스패치마다
	BufferHandle m_tsrCB;                           // b4 Dynamic (TsrConstants). TSR 이 도는 프레임에 한 번 (RendererTsr.cpp)
	bool m_probeFailed = false;                     // 텍스처·셋 생성 실패 (다시 시도하지 않음)
	bool m_probeCaptureActive = false;              // 캡처 패스 중 (DrawItems 가 스키닝 메시를 건너뜀)
	uint64_t m_probeCaptureCount = 0;               // 지금까지 찍은 횟수 (통계·로그)
	uint64_t m_probeFrame = 0;                      // PrepareReflectionProbes 를 부른 횟수 (ProbeState::seenFrame)
	// 디퍼드 데칼 (RendererDecal.cpp). 데칼 컴포넌트마다 상수버퍼 (b3, Dynamic) 와 데칼 셋 하나.
	// 씬에서 사라진 데칼은 다음 Prepare 가 지움.
	struct GpuDecal
	{
		BufferHandle constants;
		ResourceSetHandle set;
		std::string baseColorName, normalName, metallicRoughnessName;   // 셋을 만들 때의 텍스처 이름 (바뀌면 다시 찾음)
		uint64_t textureGeneration = ~0ull;                               // 그때의 텍스처 캐시 세대
		TextureHandle boundBaseColor, boundNormal, boundMetallicRoughness;
		SamplerHandle boundSampler;
		uint32_t referenceWidth = 0, referenceHeight = 0;                // 밉 기준 텍스처 (기본색, 없으면 노멀·금속성-거칠기) 의 크기. 0 = 흰색 대체
		float lodOffsetNormal = 0.0f, lodOffsetMetallicRoughness = 0.0f;
		uint64_t seenFrame = 0;
	};
	// GPU 자원의 키: 배치 데칼은 (컴포넌트, 0), 풀은 (컴포넌트, 칸 번호)
	struct DecalKey
	{
		const void* owner = nullptr;
		uint32_t slot = 0;
		bool operator==(const DecalKey&) const = default;
	};
	struct DecalKeyHash
	{
		size_t operator()(const DecalKey& key) const { return std::hash<const void*>()(key.owner) ^ (static_cast<size_t>(key.slot) * 0x9E3779B97F4A7C15ull); }
	};
	GpuDecal* PrepareGpuDecal(const DecalKey& key, const DecalLook& look, const Scene& scene);
	struct FrameDecal
	{
		const GpuDecal* gpu = nullptr;
		DirectX::XMFLOAT3 center;           // 상자 중심 (월드)
		DirectX::XMFLOAT3 extent;           // 상자 반길이 (월드, 축마다)
		DirectX::XMFLOAT4 orientation;      // 상자 회전 (쿼터니언) — 절두체 검사
		bool affectColor = true;
		bool affectSurface = false;         // 노멀 (노멀 텍스처가 있을 때) 이나 거칠기를 바꿈 → 노멀·거칠기 드로우 (3단계)
		uint64_t runtimeSerial = 0;         // 0 = 배치 데칼, 그 밖 = 풀 칸이 생긴 순번 (뷰 상한을 넘으면 작은 것부터 뺌)
	};
	std::unordered_map<DecalKey, GpuDecal, DecalKeyHash> m_gpuDecals;
	std::vector<FrameDecal> m_frameDecals;                     // 이번 프레임 그릴 데칼 (sortOrder 순)
	std::vector<uint32_t> m_visibleDecals;                     // RenderDecals 의 뷰마다 절두체 안 (m_frameDecals 번호)
	uint64_t m_decalFrame = 0;
	PipelineHandle m_decalPipelines[DecalPipeline_Count];
	double m_waveAccum = 0.0;              // 아직 걸음으로 쓰지 않은 시간 (초)
	float m_waveIdleTime = 0.0f;           // 마지막 발이 사라진 뒤 지난 시간 (반감기 10 번이 지나면 멈추고 지움)
	uint64_t m_waveRainObject = 0;         // 파동을 만든 Rain 오브젝트 (바뀌면 지움)
	uint64_t m_waveStepCount = 0;          // 지금까지 돈 걸음 수 (시험용 발 pulse 는 0 번째 걸음만, circle 의 시간)
	bool m_waveTexturesReady = false;      // 기울기 텍스처에 한 번이라도 썼음 (아니면 흰 텍스처를 꽂음)
	TextureHandle m_frameSetRainWave;      // 프레임 셋 t43 에 지금 꽂힌 텍스처 (바뀌면 UpdateFrameSet 이 셋을 다시 만듦)
	TextureHandle m_frameSetProbes;        // 프레임 셋 t47 에 지금 꽂힌 프로브 배열
	// 발 접촉 기억 (WaterInteractor, 4단계): 발마다 지난 월드 위치·닿았는지. 키 = 오브젝트 id × 64 + 발 번호
	struct WaveFootHistory
	{
		DirectX::XMFLOAT3 position = {};
		bool contact = false;
		uint64_t frame = 0;
	};
	std::unordered_map<uint64_t, WaveFootHistory> m_waveFootHistory;
	std::vector<WaveFootDebug> m_waveFeetDebug;   // GetWaveFeetDebug
	uint64_t m_waveFrame = 0;
	// 선택 외곽선
	std::vector<uint64_t> m_outlineIds;    // SetOutlineObjects (GameObject id)
	std::vector<uint32_t> m_outlineItems;  // 이번 프레임 외곽선을 그릴 m_drawList 인덱스 (RenderOutlinePass 가 채움, 할당 재사용)
	BufferHandle m_outlineCB;              // b4 Dynamic (OutlineConstants). 찍기·외곽선 드로우 전에 한 번씩
	ResourceSetHandle m_outlineSet;        // Layout_Outline { b4 }
	PipelineHandle m_outlinePipelines[2][2][2];   // [skinned][mark][srgbOutput]. 핫리로드·InvalidatePipelines 때 비움
	DirectX::XMFLOAT3 m_outlineColor = { 1.0f, 0.42f, 0.03f };   // 선형 주황 (출력이 sRGB 뷰면 약 (255, 173, 49))
	float m_outlineWidth = 2.0f;           // 픽셀
	TextureHandle m_rainMap;               // 차폐 맵 (D32, DSV + SRV). 비가 처음 생길 때·해상도가 바뀔 때 만듦
	uint32_t m_rainMapResolution = 0;
	TextureHandle m_frameSetRainMap;       // 프레임 셋 t24 에 지금 꽂힌 텍스처 (바뀌면 UpdateFrameSet 이 셋을 다시 만듦)
	PipelineHandle m_rainPipeline;
	PipelineHandle m_rainSplashPipeline;
	float m_rainWetness = 0.0f;            // 보간된 젖음 (0..1)
	float m_rainLastTime = 0.0f;           // 지난 프레임의 totalTime (젖음 보간의 dt)
	uint64_t m_rainPrevObject = 0;         // 지난 프레임의 Rain 오브젝트 id. 다르면 (새로 생김·바뀜) 젖음을 바로 목표값으로
	bool m_rainSnapWetness = true;         // 다음 프레임 젖음을 바로 목표값으로 (ResetTemporalHistory·처음)
	bool m_rainExtraWarned = false;        // 두 번째 Rain 경고 (한 번만)
	TextureHandle m_rainSetTexture;        // 비 셋 t0 에 지금 꽂힌 튐 플립북 (없으면 흰색). 바뀌거나 텍스처 캐시 세대가 바뀌면 셋을 다시 만듦
	uint64_t m_rainSetGeneration = UINT64_MAX;
	std::string m_rainFlipbookWarned;      // 읽지 못한 플립북 이름 (같은 이름은 경고 한 번)
	BufferHandle m_debugLineVB;                       // 동적 정점 버퍼 (DebugDraw::kMaxVertices 개)
	// 게임 UI (RendererUI.cpp)
	const UIDrawList* m_uiDrawList = nullptr;
	BufferHandle m_uiVB;                              // Dynamic. 모자라면 두 배로 다시 만듦 (VB·IB 는 셋에 넣지 않고 직접 묶음)
	BufferHandle m_uiIB;
	uint32_t m_uiVertexCapacity = 0;
	uint32_t m_uiIndexCapacity = 0;
	BufferHandle m_uiCB;                              // b4 UIConstants
	ResourceSetHandle m_uiCommonSet;                  // Layout_UICommon: b4, s0
	std::unordered_map<uint64_t, ResourceSetHandle> m_uiTextureSets;   // 키 = 텍스처 핸들 (index << 32 | generation)
	uint64_t m_uiTextureGeneration = 0;               // TextureCache 세대가 바뀌면 셋 캐시를 비움
	std::vector<ResourceSetHandle> m_uiCommandSets;   // 이번 프레임 명령마다 고른 텍스처 셋
	PipelineHandle m_uiPipeline;
	PipelineHandle m_uiWorldPipeline;
	TextureHandle m_uiAtlasTexture;                   // 글리프 아틀라스 (R8). 버전이 바뀌면 새로 만듦, 아니면 dirty 만 UpdateTexture
	uint64_t m_uiAtlasVersion = 0;
	bool m_uiReady = false;                           // 이번 프레임에 UI 버퍼를 올렸음
	uint32_t m_debugLineCount = 0;                    // 올린 정점 수 (0 이면 그리지 않음)
	PipelineHandle m_tonemapPipelines[2];             // [srgbOutput]
	PipelineHandle m_postPipelines[2];                // [additive]
	PipelineHandle m_temporalPipelines[Pass_Count];   // 시간 셋 풀스크린 패스 (VelocityDebug 등). FP16 출력 1장, 깊이 없음
	ComputePipelineHandle m_computePipelines[ComputePass_Count];
	bool m_computeTried[ComputePass_Count] = {};   // 한 번 만들어 보고 실패하면 (컴퓨트 미지원 백엔드) 매 프레임 다시 시도하지 않음
	RenderSettings m_settings;
	Stats m_stats;
	uint64_t m_frameNumber = 0;

	Material m_defaultMaterial;   // GameObject.material == nullptr 일 때

	// 샘플러 프리셋과 텍스처 캐시 (2D·큐브, 내장 흰색·평평한 노멀·검은 큐브)
	static constexpr uint32_t kSamplerPresetCount = 5;
	SamplerHandle m_samplers[kSamplerPresetCount];
	TextureCache m_textures;

	EnvironmentBinding m_environment;        // 이번 프레임 (ResolveEnvironment)
	PostProcessSettings m_postSettings;      // 이번 프레임 (ResolveEnvironment 가 씬의 환경에서 복사)
	ShadowSettings m_shadowSettings;         // 이번 프레임 (Render 가 맨 앞에서 씬의 환경에서 복사. 그림자 행렬과 b0 가 씀)
	FogSettings m_fogSettings;               // 이번 프레임 (씬 환경에서 복사)
	PipelineHandle m_fogPipeline;
	EnvironmentBinding m_boundEnvironment;   // 지금 m_frameSet 에 꽂힌 것. 비우면 다음 UpdateFrameSet 이 셋을 다시 만듦

	// 그림자 맵 (D32_FLOAT, DSV + SRV) 과 비교 샘플러. 상태는 Barrier 로 전이함 (현재 상태는 RHI 가 추적).
	TextureHandle m_shadowMap;
	SamplerHandle m_shadowSampler;
	TextureHandle m_csmMap;   // 방향광 CSM 전용 아틀라스 (kCsmAtlasWidth × kCsmAtlasHeight, 같은 비교 샘플러)

	// 뷰 타깃. 메인: 에디터면 씬 뷰 크기(SetSceneTarget, color 있음), 게임 모드면 출력 크기(EnsureGameTarget,
	// color 없음 — 톤 패스가 백버퍼에 씀). 둘 다 hdr·깊이는 그 크기 × TSR 렌더 배율.
	// 미리보기: 선택한 카메라 오브젝트의 시점 (SetPreviewTarget).
	ViewTarget m_mainView;
	ViewTarget m_previewView;
	// TSR (RendererTsr.cpp).
	// m_mainView 는 렌더 크기로 그리고 (color 만 출력 크기), TSR 이 m_mainPost.hdr (출력 크기) 에 씀.
	// 그 뒤 후처리·톤 패스·외곽선·캔버스는 m_mainPost 를 씀.
	// m_mainPost 의 깊이는 배율 1 이면 m_mainView.depth 를 빌리고 (borrowedDepth),
	// 아니면 TSR 깊이 PS 가 만든 출력 크기 D24S8 을 씀.
	// 속도는 m_mainView.velocity 를 빌림 (모션 블러가 UV 로 읽음).
	// TSR 경로가 아닌 프레임은 쓰지 않음 (옛 경로 그대로).
	struct TsrTargets
	{
		TextureHandle history[2];      // 출력 크기 RGBA16F (SRV + UAV). [current] 에 쓰고 [current ^ 1] 을 읽음
		TextureHandle meta[2];         // 출력 크기 RGBA16F: x = ±깜빡임, y = 잠금 수명, z = 잠금 밝기
		TextureHandle reconDepth[2];   // 렌더 크기 R32_UINT: 재구성 깊이. [current] 에 흩뿌리고 [current ^ 1] 을 지움
		TextureHandle lockLuma;        // 렌더 크기 R16F
		TextureHandle coarseLuma;      // 렌더/8 R16F (기하 평균 밝기)
		TextureHandle reactive;        // 렌더 크기 R8
		TextureHandle opaque;          // 렌더 크기 RGBA16F: 효과 패스 전 hdr (반응 마스크)
		ResourceSetHandle prepareSet[2];
		ResourceSetHandle accumulateSet[2];
		ResourceSetHandle depthSet;    // 출력 깊이 PS { b4, t23 }
		TextureHandle sourceHdr;       // 셋을 만들 때의 m_mainView.hdr (바뀌면 다시 만듦)
		TextureHandle targetHdr;       // 셋을 만들 때의 m_mainPost.hdr
		uint32_t renderWidth = 0, renderHeight = 0, outputWidth = 0, outputHeight = 0;
		uint32_t current = 0;
		bool historyValid = false;
		bool ranLastFrame = false;
		bool opaqueCopied = false;     // 이번 프레임 효과 패스 전 사본을 떴음 (반응 마스크 있음)
		bool failed = false;           // 만들기 실패 (크기가 바뀔 때까지 다시 시도하지 않음)
	};
	TsrTargets m_tsr;
	ViewTarget m_mainPost;
	float m_mainRenderScale = 1.0f;   // m_mainView 를 만든 배율
	bool m_tsrThisFrame = false;      // 이번 프레임 메인 뷰가 TSR 경로 (Render 첫머리에 정함)
	float m_mainJitterX = 0.0f;       // 이번 프레임 메인 뷰 지터 (NDC)
	float m_mainJitterY = 0.0f;
	uint32_t m_mainJitterPhases = 8;  // 지터 위상 수 (TSR 배율 < 1 이면 ceil(8 · 배율⁻²))
	PipelineHandle m_tsrDepthPipeline;
	float m_materialMipBias = 0.0f;   // 이번 프레임 재질 샘플러 밉 바이어스
	std::unordered_map<uint32_t, SamplerHandle> m_biasedSamplers;   // (프리셋, 바이어스 × 100) → 샘플러. 종료 때 지움
	uint32_t m_sceneWidth = 0;   // SetSceneTarget 이 요청한 씬 뷰 크기 (0 = 오프스크린 아님)
	uint32_t m_sceneHeight = 0;
	uint32_t m_outputWidth = 0;   // 게임 모드 출력(백버퍼) 크기 — SetOutputSize
	uint32_t m_outputHeight = 0;
	uint32_t m_gameTargetWidth = 0;    // 게임 모드 메인 뷰를 만든 출력 크기 (렌더 크기는 × TSR 배율)
	uint32_t m_gameTargetHeight = 0;
	PostStageThumb m_stageThumbs[kPostStageCount];   // 단계별 썸네일 (RGBA8, 폭 384). 요청이 있을 때 처음 만듦
	uint32_t m_thumbWidth = 0;
	uint32_t m_thumbHeight = 0;
	bool m_postCaptureRequested = false;   // 창이 이번 프레임에 요청함 → 다음 Render 가 읽고 지움
	bool m_postCapture = false;            // 이번 Render 가 캡처함
	const Camera* m_previewCamera = nullptr;
	float m_frameDeltaTime = 1.0f / 60.0f;   // SetFrameDeltaTime
	uint64_t m_previewSourceId = 0;          // 이번 프레임 미리보기 카메라의 오브젝트 id (SetPreviewCamera)
	uint64_t m_previewLastSourceId = 0;      // 지난번 미리보기를 그린 오브젝트 id. 다르면 미리보기 뷰 히스토리 리셋
	bool m_shadowEnabledThisFrame = false;
	ShadowView m_shadowViews[MAX_SHADOW_VIEWS];
	uint32_t m_shadowViewCount = 0;
	uint32_t m_skippedShadowLights = 0;   // castShadows 인데 자리가 없어 그림자를 못 받은 조명 수
	uint32_t m_usedLocalTiles = 0;        // 이번 프레임에 쓴 지역광 타일 수 (0..kShadowLocalTileCount)
	// CSM (이번 프레임). 그림자는 메인 카메라 기준으로 한 번만 만들어서, 미리보기 패스에서도 PS 가 이 값으로
	// 캐스케이드를 고름.
	uint32_t m_cascadeCount = 0;              // 0 = CSM 아님
	DirectX::XMFLOAT4 m_cascadeSplits = {};   // 캐스케이드 i 가 끝나는 카메라 전방 거리 (없는 칸은 0). CSM 이 꺼져 있으면 x = 단일 뷰 가장자리 페이드 폭
	DirectX::XMFLOAT3 m_cascadeOrigin = {};   // 캐스케이드를 계산한 카메라의 위치·전방
	DirectX::XMFLOAT3 m_cascadeForward = {};
	DirectX::XMFLOAT3 m_cascadeCorners[4][8] = {};   // 에디터 오버레이용 (GetCascadeFrustumCorners)
	bool m_cullFrozen = false;          // SetCullFreeze
	CullFreezeParts m_cullFreezeParts;  // 고정 중 사본을 쓰는 항목
	Camera m_cullFreezeCamera;          // 고정 중일 때 켜 둔 항목을 계산하는 카메라 사본

	// Scene이 메시(shared_ptr)·재질(unique_ptr)을 힙에 따로 두므로 포인터가 안정적임. 그래서 키로 씀.
	std::unordered_map<const Mesh*, GpuMesh> m_gpuMeshes;
	std::unordered_map<const Material*, GpuMaterial> m_gpuMaterials;
	std::vector<DrawItem> m_drawList;
	// 메시 LOD: 연결된 메시를 쓰는 오브젝트의 먼 메시 항목 (정렬하지 않음 — 오브젝트 순회 순서).
	// 카메라 뷰의 DrawItems 만 봄 — 그림자·비 차폐·외곽선·GPU 컬링·통계는 m_drawList 만 보므로 이 기능과 무관함.
	std::vector<DrawItem> m_farItems;
	uint64_t m_lodStamp = 0;   // RebuildDrawList 마다 1 증가 (GpuMesh::lodStamp)
	std::vector<const DrawItem*> m_blendedScratch;   // DrawItems 가 뷰마다 거리순으로 다시 정렬하는 블렌딩 항목 (재사용 버퍼)
	std::vector<const DrawItem*> m_visibleScratch;   // 패스(뷰)마다 컬링을 통과한 불투명 항목 (정렬 순서 유지). 인스턴싱 배치의 입력
	// 인스턴싱 (3단계)
	std::vector<InstanceRun> m_instanceRuns;         // PrepareInstanceRuns 의 결과 (m_visibleScratch 를 나눈 것)
	std::vector<InstanceData> m_instanceData;        // t21 에 올릴 행렬 (m_objects 순서)
	std::vector<uint32_t> m_instanceStreamData;      // 이번 패스의 인스턴스 스트림 (배치마다 오브젝트 번호)
	// 메시 LOD (DrawItems).
	// 보이는 목록을 가까운 항목 · 먼 항목 · 경계의 가까운 항목 · 경계의 먼 항목 순으로 이어 붙임 —
	// 같은 키가 붙어 있어야 배치가 끊기지 않고, 크로스페이드 배치는 다른 PSO 라 섞이면 안 됨.
	// m_visibleFade 는 m_visibleScratch 와 같은 길이의 크로스페이드 비트임 (LodFade.hlsli, 0 = 없음).
	struct FadeEntry
	{
		const DrawItem* item;
		uint32_t bits;
	};
	std::vector<const DrawItem*> m_lodFarScratch;
	std::vector<FadeEntry> m_lodFadeNearScratch;
	std::vector<FadeEntry> m_lodFadeFarScratch;
	std::vector<uint32_t> m_visibleFade;
	BufferHandle m_instanceBuffer;                   // t21 StructuredBuffer<InstanceData>, Dynamic. 오브젝트 셋에 꽂힘 — 키우면 셋도 다시 만듦
	uint32_t m_instanceCapacity = 0;
	BufferHandle m_instanceStream;                   // 슬롯 1 정점 버퍼 (uint, Dynamic). 패스마다 통째로 다시 올림
	uint32_t m_instanceStreamCapacity = 0;
	// GPU 컬링 (4단계). 배치는 m_drawList 의 [firstItem, firstItem + itemCount),
	// 스트림 구간은 CullBatch::streamBase 부터 itemCount 칸.
	struct CullBatchRange
	{
		uint32_t firstItem = 0;
		uint32_t itemCount = 0;
	};
	std::vector<CullBatchRange> m_cullRanges;
	std::vector<int32_t> m_itemCullBatch;            // m_drawList 번호 → 배치 번호 (−1 = CPU 경로)
	std::vector<CullCandidate> m_cullCandidateData;
	std::vector<CullBatch> m_cullBatchData;
	std::vector<uint32_t> m_cullExpectedScratch;     // 검증: 이번 프레임 배치마다 CPU 컬링 수
	std::vector<uint32_t> m_cullDrawScratch;         // DrawItems 가 이번 패스에 그릴 배치 번호
	BufferHandle m_cullCB;                           // b0 InstanceCullConstants (Dynamic)
	BufferHandle m_cullCandidates;                   // t0 (Dynamic)
	BufferHandle m_cullBatches;                      // t1 (Dynamic)
	BufferHandle m_cullArgs;                         // u0 Raw | UAV | IndirectArgs (Default) — 배치마다 20 B
	BufferHandle m_cullStream;                       // u1 Raw | UAV | Vertex (Default, stride 4) — 그리기 때 슬롯 1
	uint32_t m_cullCandidateCapacity = 0;
	uint32_t m_cullBatchCapacity = 0;
	ResourceSetHandle m_cullSet;                     // Layout_InstanceCull. 버퍼를 키우면 다시 만듦
	bool m_gpuCullThisFrame = false;
	static constexpr uint32_t kCullReadbackSlots = kFrameCount + 1;
	BufferHandle m_cullReadback[kCullReadbackSlots]; // Staging, m_cullArgs 와 같은 크기 (키우면 다시 만들고 대기 중인 것은 버림)
	std::vector<uint32_t> m_cullExpected[kCullReadbackSlots];   // 복사한 프레임의 CPU 컬링 수 (배치마다)
	uint64_t m_cullCopyFrame[kCullReadbackSlots] = {};
	bool m_cullPending[kCullReadbackSlots] = {};
	uint32_t m_cullReadbackCursor = 0;
	uint64_t m_cullFrame = 0;
	uint32_t m_cullVerifyFrames = 0;                 // 검증한 프레임 수 / 그중 배치 수가 하나라도 다른 프레임 수
	uint32_t m_cullVerifyMismatchFrames = 0;
	// 가림 컬링 (RendererOcclusion.cpp)
	struct OcclusionBatch
	{
		const DrawItem* item;      // 배치의 첫 항목 (m_drawList 안, 이번 프레임만 유효)
		PipelineHandle pipeline;   // 인스턴스 G-buffer PSO
		float distance;            // 카메라에서 가장 가까운 후보까지 (경계 구 겉면)
	};
	std::vector<OcclusionBatch> m_occRanges;
	std::vector<uint32_t> m_occOrder;   // 배치를 그릴 순서 (가까운 것부터)
	std::vector<OcclusionCandidate> m_occCandidateData;
	std::vector<CullBatch> m_occBatchData;
	std::vector<uint32_t> m_occReadScratch;
	BufferHandle m_occCB;
	BufferHandle m_occCandidates;
	BufferHandle m_occBatches;
	BufferHandle m_occArgs;     // 앞·뒤 패스 두 벌
	BufferHandle m_occStream;   // 앞·뒤 패스 두 벌. 그리기 때 슬롯 1
	BufferHandle m_occFlags;
	BufferHandle m_hizBuffer;   // 깊이 피라미드 (프레임 사이에 남음)
	ResourceSetHandle m_occSet;
	ResourceSetHandle m_hizSet;
	TextureHandle m_hizDepth;   // m_hizSet 이 가리키는 깊이. 메인 뷰를 다시 만들면 달라짐
	uint32_t m_hizWidth = 0;
	uint32_t m_hizHeight = 0;
	uint32_t m_occCandidateCapacity = 0;
	uint32_t m_occBatchCapacity = 0;
	DirectX::XMFLOAT4X4 m_hizViewProj = {};   // 피라미드를 만든 프레임의 viewProj (전치)
	bool m_hizValid = false;
	bool m_occlusionThisFrame = false;
	BufferHandle m_occReadback[kCullReadbackSlots];
	uint64_t m_occCopyFrame[kCullReadbackSlots] = {};
	uint32_t m_occCopyBatches[kCullReadbackSlots] = {};
	bool m_occPending[kCullReadbackSlots] = {};
	uint32_t m_occReadbackCursor = 0;
	uint64_t m_occFrame = 0;
	uint32_t m_occVisible[2] = {};
	uint32_t m_occTriangles = 0;
	std::vector<ObjectData> m_objects;               // 이번 프레임에 그릴 오브젝트 (DrawItem::object 가 가리킴). BuildDrawList 가 채움
	// 속도 버퍼의 오브젝트 상태. 월드 행렬은 id 로 찾는 표 한 벌(MotionTable — 할당 없이 덮어씀),
	// 스키닝 팔레트는 두 벌을 맞바꿈
	// ([m_motionCurrent] = 이번 프레임, 나머지 = 지난 프레임, 씬의 팔레트 그대로 전치 전).
	// 표의 paletteOffset 은 그 프레임의 벌 안 위치.
	MotionTable m_motionTable;
	std::vector<DirectX::XMFLOAT4X4> m_motionPalettes[2];
	uint32_t m_motionCurrent = 0;
	// BuildDrawList 의 계층 순회 스택. 프레임마다 재사용함.
	// 칸 하나 = 자식이 있는 오브젝트 하나 + 그 월드 행렬 + 다음에 방문할 자식 번호.
	struct HierarchyFrame
	{
		const GameObject* node;
		size_t next;
		DirectX::XMFLOAT4X4 world;
		const Highlight* highlight;   // node 에 적용되는 강조 (node 자신 또는 가장 가까운 조상의 것). 자식이 물려받음
		const Dissolve* dissolve;     // 같은 규칙의 디졸브
		int32_t cacheNode;            // node 의 그리기 목록 캐시 칸 번호 (기록하지 않으면 −1)
	};
	std::vector<HierarchyFrame> m_hierarchyStack;

	// ---- 그리기 목록 캐시 (docs/features/draw-list-cache/draw-list-cache-plan.html, RendererDrawListCache.cpp) ----
	// 칸 하나 = RebuildDrawList 가 방문한 오브젝트 하나
	// (메시가 없는 것도 포함 — 자식에게 월드 행렬을 넘기거나 이미터일 수 있음).
	// 순서는 방문 순서 (부모 → 자식)라 앞에서부터 돌면 부모가 항상 먼저 처리됨.
	struct DrawCacheNode
	{
		const GameObject* object = nullptr;   // 구조 번호가 그대로인 동안만 유효 (지우면 번호가 오름)
		uint64_t id = 0;                      // 속도 버퍼 표 동기화용 (object 가 지워졌어도 읽을 수 있게 따로 둠)
		uint64_t stamp = 0;                   // 마지막으로 본 Transform 바뀜 번호
		DirectX::XMFLOAT4X4 world;            // 마지막 월드 행렬 (전치 전). 자식의 부모 행렬
		const Mesh* mesh = nullptr;           // objectIndex 가 있으면 그 메시
		const Highlight* highlight = nullptr; // 만들 때 적용된 강조·디졸브 (자기나 조상의 것)
		const Dissolve* dissolve = nullptr;
		int32_t parent = -1;                  // 부모 칸 번호
		int32_t objectIndex = -1;             // m_objects 번호. 그리지 않는 오브젝트면 −1
		bool hasBehaviours = false;           // 컴포넌트가 있음 — 매 프레임 강조·디졸브·바다를 다시 찾고 이미터를 모음
		bool perFrame = false;                // 매 프레임 자세를 다시 계산 (컴포넌트, 물려받은 강조·디졸브, 스키닝)
		bool mirrored = false;                // 월드 행렬식 < 0 (PSO 키). 바뀌면 다시 만듦
		bool dissolving = false;              // 디졸브 진행도 > 0 (그림자 PSO). 바뀌면 다시 만듦
		bool ocean = false;                   // 이 프레임의 바다 (CollectOcean 이 참)
		bool skinned = false;
		bool moved = false;                   // 이번 프레임 처리 중 표시 (자식이 부모가 움직였는지 봄)
	};
	struct DrawCacheMaterial
	{
		const Material* material = nullptr;
		uint32_t key = 0;                     // MaterialStructureKey — PSO·플래그에 들어가는 필드
		const GpuMaterial* gpu = nullptr;
	};
	struct DrawListCache
	{
		bool valid = false;
		bool recording = false;               // RebuildDrawList 중 (GetOrCreateGpuMaterial 이 처음 본 재질을 materials 에 넣음)
		bool buildFailed = false;             // 만드는 중 GPU 메시·재질·PSO 를 못 만든 항목이 있음 → 캐시하지 않음 (다음 프레임에 다시 시도)
		bool motionStale = false;             // 캐시 프레임이 있었음: 정적인 오브젝트는 속도 버퍼 표에 쓰지 않았으므로 다시 만들 때 먼저 채움
		const Scene* scene = nullptr;
		uint64_t structure = 0;
		bool wireframe = false, cullBack = false, meshLod = false, lodFade = false, rain = false, hairDeferred = false;
		std::vector<uint64_t> outlineIds;
		std::vector<DrawCacheNode> nodes;
		std::vector<DrawCacheMaterial> materials;
		std::vector<uint32_t> touched;        // 이번 프레임에 다시 계산한 칸
		std::vector<uint32_t> lastTouched;    // 지난 프레임에 prevWorld ≠ world 였을 수 있는 칸 (이번에 안 움직이면 prevWorld 를 되돌림)
		uint64_t rebuilds = 0;                // 누적 RebuildDrawList 호출 수 (검증 모드의 정답 만들기 포함). GpuMaterial::cacheBuild 표식으로도 씀
		uint64_t reusedFrames = 0;            // 누적: 캐시를 쓴 프레임 / 이유별로 다시 만든 프레임 (kDrawListReasons 순서)
		uint64_t reasonCounts[16] = {};
		uint64_t verifyFrames = 0;            // --verify-draw-list-cache: 비교한 프레임 수 / 다른 값이 나온 프레임 수
		uint64_t verifyMismatchFrames = 0;
	};
	DrawListCache m_drawCache;
	static uint32_t MaterialStructureKey(const Material& material);
public:
	uint64_t GetDrawListVerifyFrames() const { return m_drawCache.verifyFrames; }
	uint64_t GetDrawListVerifyMismatchFrames() const { return m_drawCache.verifyMismatchFrames; }
	uint64_t GetDrawListRebuilds() const { return m_drawCache.rebuilds; }
	// "reused=N structure=N material=N …" (0 인 이유는 뺌). 자동 검증 로그·보고서용
	std::string GetDrawListCacheSummary() const;
private:

	// 핫리로드: 감시하는 소스 파일과 마지막 수정 시각
	struct WatchedFile
	{
		std::wstring path;
		uint64_t writeTime = 0;
	};
	std::vector<WatchedFile> m_watched;
	float m_nextWatchTime = 0.0f;
};
