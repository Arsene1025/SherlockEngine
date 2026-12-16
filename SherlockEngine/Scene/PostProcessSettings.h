#pragma once

#include <cstdint>

// 후처리 설정.
// 씬의 환경(SceneEnvironment::post)에 들어가 씬 JSON 으로 저장·복원·되돌리기됨.
// Renderer 는 이 값을 읽어 HDR 구간(블러·블룸 등)과 톤 패스(GreyScale 등 색 효과)를 정함.
// 효과를 추가할 때: 여기에 필드 → SceneSerializer 의 환경 JSON →
// DebugUI 의 후처리 섹션 → Renderer 의 후처리 체인 순으로 늘림.
//
// 순서는 Renderer 가 고정함 (사용자가 바꿀 수 없음):
//   HDR 구간  TAA → 피사계 심도 → 모션 블러 → 블러 → 블룸.
//             선형 HDR 값에서 해야 1 을 넘는 밝기가 살아 있음.
//             모션 블러가 블룸 앞이라 밝은 줄무늬가 번진 뒤에 퍼짐.
//   톤 패스   노출 → ACES → 색 효과(GreyScale …)
struct PostProcessSettings
{
	// 가우시안 블러 (가로·세로 분리). 반경은 "720p 기준 픽셀"이라 출력 높이에 비례해 늘고 줆 —
	// 씬 뷰 크기를 바꿔도, 카메라 미리보기(작은 타깃)에서도 모양이 같음.
	bool blurEnabled = false;
	float blurRadius = 4.0f;

	// 블룸: 밝기가 threshold 를 넘는 부분을 뽑아(knee 로 부드럽게) 축소 체인으로 흐린 뒤 intensity 만큼 더함.
	bool bloomEnabled = false;
	float bloomThreshold = 1.0f;
	float bloomKnee = 0.5f;
	float bloomIntensity = 0.5f;

	// 톤 패스의 색 효과. 0 = 원본, 1 = 완전한 흑백.
	float greyscale = 0.0f;

	// 모션 블러 (속도 버퍼를 따라 번짐, Shaders/MotionBlurPixelShader.hlsl).
	// 카메라 움직임과 오브젝트 움직임 둘 다 번짐.
	//   intensity  셔터 배율: 한 프레임 이동량 × 이 값이 번지는 길이 (0.5 = 180° 셔터). 0~1
	//   maxRadius  번지는 길이 상한, 720p 기준 픽셀 (blurRadius 와 같은 관례 — 출력 높이에 비례).
	//              물체나 카메라가 순간이동한 프레임에 지나치게 길게 번지는 것을 막음
	//   samples    샘플 수 4~32
	//   targetFps  기준 프레임레이트. 번지는 길이를 "이 fps 였다면 한 프레임에 움직였을 거리" 로 맞춤 —
	//              실제 프레임이 300·1600 fps 로 돌아도 60 fps 와 같은 길이로 번짐: 속도 × (1/targetFps) / dt.
	//              0 = 맞추지 않음 (한 프레임 이동량 그대로)
	bool motionBlurEnabled = false;
	float motionBlurIntensity = 0.5f;
	float motionBlurMaxRadius = 32.0f;
	int motionBlurSamples = 12;
	float motionBlurTargetFps = 60.0f;

	// TAA (Shaders/TaaPixelShader.hlsl).
	// 투영을 프레임마다 1 픽셀보다 작게 조금씩 흔들고(지터) 지난 결과와 섞어 계단·깜빡임을 줄임.
	//   feedback          이번 프레임의 비중 (0.1 = 약 10 프레임 평균). 0.02~1.
	//                     1 이면 섞지 않음 (배관 검증용). velocityFeedback 를 끄면 이 값 하나를 씀
	//   velocityFeedback  켜면 이번 프레임 비중을 픽셀마다 화면 속도로 고름
	//                     (docs/features/taa-adaptive/taa-velocity-feedback-plan.html).
	//                     속도 0 → feedbackStill, feedbackSpeed (픽셀/프레임) 이상 → feedbackMoving,
	//                     사이는 선형. 정지 화면은 오래 평균해 먼 곳 반짝임을 줄이고,
	//                     움직이는 곳은 이번 프레임을 많이 써서 잔상·흐림을 줄임.
	//                     정지 비중 0.06 은 속도 버퍼에 속도를 기록하지 않는 비 줄기·튐이
	//                     너무 옅어지지 않게 0.04 에서 올린 값
	//                     (docs/features/taa-adaptive/taa-velocity-feedback-record.html)
	//   flickerDetection  켜면 정지 픽셀의 밝기가 히스토리 위아래로 오르내리는지(지터 깜빡임)
	//                     픽셀마다 기억함. 깜빡이는 만큼 클립 상자를 1 → flickerGammaMax 배로 넓히고
	//                     이번 프레임 비중을 최대 절반으로 줄여 히스토리를 지킴
	//                     (docs/features/taa-adaptive/taa-flicker-detection-plan.html).
	//                     정지 픽셀만 적용 — 움직이는 픽셀은 속도 비중이 맡음
	bool taaEnabled = false;
	float taaFeedback = 0.1f;
	bool taaVelocityFeedback = true;
	float taaFeedbackStill = 0.06f;
	float taaFeedbackMoving = 0.2f;
	float taaFeedbackSpeed = 2.0f;
	//   filterWidth  이번 프레임 재구성 필터 폭 (픽셀, 0 = 끔):
	//                깜빡이는 픽셀의 이번 색을 3×3 이웃에서 지터만큼 옮긴 가우시안으로 다시 모음.
	//                깜빡임 감지가 켜져 있거나 filterMinBlend 가 0 보다 커야 동작 (같은 계획 11장)
	float taaFilterWidth = 1.0f;
	//   filterMinBlend  필터를 섞는 최소 비율 (0 = 깜빡이는 픽셀에만 f 만큼, 1 = 모든 픽셀).
	//                   감지를 꺼도 이 값만큼은 섞음
	float taaFilterMinBlend = 0.0f;
	bool taaFlickerDetection = true;
	float taaFlickerGammaMax = 2.5f;
	//   mode
	//                     0 = 옛 TAA (TaaPixelShader.hlsl)
	//                     1 = TSR 식 누적 (docs/features/tsr/tsr-plan.html):
	//                         잠금·깊이 거절·반응 마스크를 쓰고,
	//                         출력 해상도에서 누적해 렌더 스케일 < 1 이면 업스케일도 함.
	//                         위 비중·깜빡임·필터 값을 같이 씀 (γ 넓히기는 쓰지 않음). 메인 뷰에서만 돎
	int taaMode = 0;

	// 피사계 심도 (docs/features/dof/dof-plan.html, Graphics/RendererDof.cpp).
	// 얇은 렌즈 모형: 카메라 fovY 와 센서 높이로 초점 거리 f 를 구함.
	// f = 0.5 · 센서 높이 / tan(fovY / 2), 조리개 지름 A = f / N.
	// 초점을 맞춘 거리 S 에서 벗어난 깊이일수록 착란원(CoC)이 커져 흐려짐.
	// TAA 뒤·모션 블러 앞에서 돎. 원근 카메라만 적용 (직교 카메라는 건너뜀).
	//   fStop          조리개 값 N (작을수록 많이 흐려짐). 0.7~32
	//   sensorHeight   센서 높이 (mm). 24 = 풀프레임.
	//                  fovY 가 같으면 센서가 클수록 f 가 길어져 더 흐려짐
	//   focusMode      0 = 수동 (focusDistance),
	//                  1 = 화면 점 (focusPoint 둘레 깊이의 중앙값, GPU),
	//                  2 = 오브젝트 (focusObject 의 경계 중심)
	//   focusDistance  수동 초점 거리 (m, 뷰 공간 z)
	//   focusPoint     화면 점 (UV, 0..1, v 가 아래 방향)
	//   focusObject    오브젝트 ID (GameObject::GetId). 0 이거나 없으면 수동 거리를 씀
	//   fitObject      오브젝트 모드에서 그 오브젝트 앞뒤 끝이 허용 착란원 안에 들도록
	//                  조리개 값을 맞춤 (fStop 대신)
	//   focusSpeed     초점이 목표로 다가가는 빠르기 (1/초, 지수 감쇠). 0 = 바로 맞춤
	//   maxRadius      CoC 반경 상한 (720p 기준 픽셀, 출력 높이에 비례)
	//   rings          모으기 표본 고리 수 2~4 (고리 k 에 8k 개: 25·49·81 개)
	bool dofEnabled = false;
	float dofFStop = 2.8f;
	float dofSensorHeight = 24.0f;
	int dofFocusMode = 0;
	float dofFocusDistance = 4.0f;
	float dofFocusPointX = 0.5f;
	float dofFocusPointY = 0.5f;
	uint64_t dofFocusObject = 0;
	bool dofFitObject = false;
	float dofFocusSpeed = 8.0f;
	float dofMaxRadius = 16.0f;
	int dofRings = 3;

	// 화면 공간 반사 (SSR).
	// (docs/features/puddle-water/puddle-water-plan.html, Graphics/RendererSsr.cpp)
	// 디퍼드 경로에서만 돎: 디퍼드 라이팅·SSS 뒤, 포워드 앞에서 매끈한 G-buffer 픽셀의
	// 반사 광선을 깊이 버퍼 위로 진행시켜 맞은 자리의 hdr 색으로 큐브맵 반사를 바꿔치기함
	// (프레넬은 큐브맵 반사와 같은 BRDF 항).
	// HDR 후처리가 아니라 씬 패스 안에서 돎 (AnyHdrEffect 에 넣지 않음).
	//   intensity     큐브맵 반사를 SSR 로 바꾸는 몫 (0~1)
	//   maxRoughness  이보다 거친 픽셀은 SSR 을 쓰지 않음.
	//                 0.6 × 상한부터 상한까지 신뢰도를 1 → 0 으로 낮춤
	//   maxDistance   광선의 최대 길이 (월드 m)
	//   steps         선형 진행 걸음 수 (이진 탐색 5 번은 따로)
	//   thickness     광선이 표면 뒤로 이만큼까지 들어가면 맞은 것으로 봄 (단위: m)
	//   edgeFade      화면 가장자리에서 화면 크기 대비 이 몫만큼 신뢰도를 낮춤
	bool ssrEnabled = false;
	float ssrIntensity = 1.0f;
	float ssrMaxRoughness = 0.3f;
	float ssrMaxDistance = 30.0f;
	int ssrSteps = 48;
	float ssrThickness = 0.3f;
	float ssrEdgeFade = 0.1f;

	bool AnyHdrEffect() const { return blurEnabled || bloomEnabled || motionBlurEnabled || taaEnabled || dofEnabled; }
};
