#pragma once
#include <cstdint>
#include <cstddef>
#include <DirectXMath.h>
#include "Scene/Light.h"

// 상수버퍼 레이아웃. Shaders/*.hlsli 의 cbuffer 와 바이트 단위로 같아야 함
// (헤더는 바인딩 셋 단위로 나뉨 — Common.hlsli 머리 주석의 목록).
//
// 갱신 빈도별로 나눔:
//   b0 PerFrame   프레임에 한 번. 뷰·투영·광원 ViewProj·카메라 위치·시간·그림자·
//                 환경광(IBL)·출력(노출·톤매핑) 파라미터. VS와 PS 모두.
//   b1 PerObject  드로우마다. 월드 행렬·노멀 변환용 역전치(VS), 오브젝트별 강조 색·디졸브(PS). VS와 PS.
//   b2 Lights     프레임에 한 번(조명이 바뀔 때만이어도 됨). PS만.
//   b3 Material   재질마다. 기본색·금속성·거칠기·발광·UV 배율·노멀 맵 세기·AO 세기. VS(uvScale)와 PS.
// 예전에는 b0 하나(world·view·proj·wvp, 320B)를 드로우마다 통째로 올렸음.
//
// 패킹 규칙 (HLSL "Packing Rules for Constant Variables"):
//   (1)  16바이트 레지스터 단위. 벡터는 레지스터 경계를 넘지 못함.
//        → C++의 XMFLOAT3 뒤에는 반드시 4바이트 스칼라(또는 명시적 pad)를 둬야 함.
//   (2)  matrix(float4x4) = 64B. 구조체 배열의 원소는 16B 정렬.
//   (3)  HLSL uint ↔ C++ uint32_t.
//   (4)  alignas(16)과 "sizeof % 16 == 0"은 필요조건일 뿐임. float3 두 개를 나란히
//        두면 크기는 맞아도 오프셋이 어긋남. 그래서 아래 offsetof 단언이 실제 검사임.
//
// 행렬 관례:
// HLSL은 기본적으로 column_major 로 읽고, 셰이더는 mul(v, M) 행벡터 곱을 씀.
// DirectXMath 행렬(행우선 메모리)을 그대로 올리면 HLSL이 전치된 행렬로 읽으므로
// C++에서 XMMatrixTranspose 로 전치해서 올림. #pragma pack_matrix(row_major)는 섞어 쓰지 않음.
// worldInvTranspose = (W⁻¹)ᵀ 인데 전치해서 올려야 하므로 실제로 올리는 값은 W⁻¹ 임.
//
// 레지스터 배정. D3D11의 t#/s# 는 스테이지마다 번호 공간이 하나뿐이므로 셋끼리 겹치지 않게 나눔.
// D3D12 에서는 이 구간이 그대로 디스크립터 테이블 범위가 됨.
//   재질 셋    t0..t6, t16..t20, t33..t37   s0
//              (알베도 t0, 노멀 t1, 금속성/거칠기 t2, AO t3, 발광 t4, 반사 t5·t6,
//              클리어코트 t16~t18, 투과 t19, 디졸브 노이즈 t20, 디테일 노멀 t33,
//              디테일 마스크 t34, 높이 t35, 가닥 방향 t36, SSS·투과 세기 t37, 재질 샘플러 s0)
//   프레임 셋  t8..t12, t14, t15, t24, t30, t31, t43, t47   s4, s5
//              (그림자 맵 t8, 비교 샘플러 s4, 스카이박스 t9, 환경 샘플러 s5,
//              IBL 확산 조도 t10, IBL 반사 프리필터 t11, BRDF LUT t12, CSM t14, 조명 t15,
//              비 차폐 맵 t24, 클러스터 t30·t31, 웅덩이 파동 t43, 반사 프로브 배열 t47)
// 그 밖의 셋(후처리 t13·s6·t20, 파티클, G-buffer, SSAO, 시간 셋·비닝 셋의 t7 등)은 아래 상수마다 적음.
// 한 패스에 같이 묶이지 않는 셋끼리는 번호를 같이 씀 (t7·t20·t23·t24, b4·b9·b13).

constexpr uint32_t kCBSlotPerFrame = 0;
constexpr uint32_t kCBSlotPerObject = 1;
constexpr uint32_t kCBSlotLights = 2;
constexpr uint32_t kCBSlotMaterial = 3;
constexpr uint32_t kSRVSlotAlbedo = 0;                // t0 (재질)
constexpr uint32_t kSRVSlotNormal = 1;                // t1 (재질)
constexpr uint32_t kSRVSlotMetallicRoughness = 2;     // t2 (재질, G = 거칠기, B = 금속성)
constexpr uint32_t kSRVSlotOcclusion = 3;             // t3 (재질, R = AO)
constexpr uint32_t kSRVSlotEmissive = 4;              // t4 (재질, sRGB)
constexpr uint32_t kSRVSlotSpecular = 5;              // t5 (재질, A = KHR_materials_specular 의 specularFactor 에 곱함)
constexpr uint32_t kSRVSlotSpecularColor = 6;         // t6 (재질, sRGB. KHR_materials_specular 의 specularColor 에 곱함)
constexpr uint32_t kSRVSlotClearcoat = 16;            // t16 (재질, R = KHR_materials_clearcoat 의 clearcoatFactor 에 곱함). 재질 셋은 t0~t6 에 이어 t7(시간 셋의 속도·비닝 셋의 조명 경계 구)과 t8~t15(프레임 셋, t13 은 후처리 입력)를 피해 t16 부터 씀
constexpr uint32_t kSRVSlotClearcoatRoughness = 17;   // t17 (재질, G = clearcoatRoughness 에 곱함)
constexpr uint32_t kSRVSlotClearcoatNormal = 18;      // t18 (재질, 코팅 노멀 맵. 선형)
constexpr uint32_t kSRVSlotTransmission = 19;         // t19 (재질, R = KHR_materials_transmission 의 transmissionFactor 에 곱함)
constexpr uint32_t kSRVSlotDissolveNoise = 20;        // t20 (재질, R = 디졸브 노이즈. 비면 builtin:noise). 후처리 셋의 kSRVSlotBlurWeights 와 같은 번호 — 같은 패스에 묶이지 않음
constexpr uint32_t kSRVSlotShadowMap = 8;             // t8 (프레임)
constexpr uint32_t kSRVSlotEnvironment = 9;           // t9 (프레임, 스카이박스 큐브맵)
constexpr uint32_t kSRVSlotIrradiance = 10;           // t10 (프레임, IBL 확산 조도 큐브)
constexpr uint32_t kSRVSlotPrefiltered = 11;          // t11 (프레임, IBL 반사 프리필터 큐브. 밉 = 거칠기)
constexpr uint32_t kSRVSlotBrdfLut = 12;              // t12 (프레임, split-sum BRDF LUT 2D)
constexpr uint32_t kSRVSlotCsmMap = 14;               // t14 (프레임, 방향광 CSM 전용 아틀라스. 후처리 셋의 t13 과는 셋이 달라 겹치지 않음)
constexpr uint32_t kSRVSlotLights = 15;               // t15 (프레임, 조명 구조체 버퍼 StructuredBuffer<LightData>)
constexpr uint32_t kSRVSlotSceneHdr = 13;             // t13 (후처리 셋, 후처리 패스의 입력 텍스처. 톤 패스는 HDR 씬, 블러·블룸은 앞 단계의 결과)
constexpr uint32_t kCBSlotPostParams = 4;             // b4 (후처리 셋, 패스마다 올림)
constexpr uint32_t kUAVSlotPostOutput = 0;            // u0 (컴퓨트 블러 셋, 출력 RWTexture2D)
constexpr uint32_t kSRVSlotBlurWeights = 20;          // t20 (후처리 셋·컴퓨트 블러 셋, 가우시안 가중치 StructuredBuffer<float>. 재질 셋의 디졸브 노이즈와 같은 번호 — 같은 패스에 묶이지 않음)
constexpr uint32_t kUAVSlotBlurWeights = 0;           // u0 (가중치 컴퓨트 셋, RWStructuredBuffer<float>)
constexpr uint32_t kMaxBlurRadius = 64;               // 블러 반경 상한 (픽셀). 가중치 버퍼 = kMaxBlurRadius + 1 개. 셰이더의 kMaxBlurRadius 와 같아야 함
constexpr uint32_t kCBSlotShadowPass = 5;             // b5 (프레임 셋, VS). 그림자 패스가 뷰마다 올림
constexpr uint32_t kCBSlotShadows = 6;                // b6 (프레임 셋, PS). 그림자 뷰 배열
constexpr uint32_t kCBSlotSkin = 7;                   // b7 (오브젝트 셋, VS). 스키닝 조인트 행렬 팔레트
constexpr uint32_t kCBSlotParticle = 8;               // b8 (파티클 시뮬레이션 셋·정렬 셋 CS · 그리기 셋 VS/PS). 이미터마다 한 벌, 프레임에 한 번 올림
constexpr uint32_t kSRVSlotParticles = 21;            // t21 (파티클 그리기 셋, VS. StructuredBuffer<Particle>)
constexpr uint32_t kSRVSlotParticleAlive = 22;        // t22 (파티클 그리기 셋, VS. 이번 프레임 생존 목록 StructuredBuffer<uint>, 알파 이미터는 정렬된 목록)
constexpr uint32_t kSRVSlotSceneDepth = 23;           // t23 (파티클 깊이 셋 PS · 충돌 셋 CS. 씬 깊이 Texture2D<float>, DepthRead 상태)
constexpr uint32_t kCBSlotParticleCollision = 9;      // b9 (파티클 충돌 셋, CS). 메인 카메라 행렬, 프레임에 한 번
// 알파 이미터 정렬 (바이토닉). Shaders/ParticleSort.hlsli 와 같음
constexpr uint32_t kSRVSlotParticleCounters = 24;   // t24 (정렬 셋, CS. 개수 버퍼를 SRV 로)
constexpr uint32_t kUAVSlotSortKeys = 0;            // u0 (정렬 셋, 키 = 뷰 공간 z)
constexpr uint32_t kUAVSlotSortIndices = 1;         // u1 (정렬 셋, 파티클 번호 — 그리기 셋의 t22 가 됨)
constexpr uint32_t kCBSlotParticleSortView = 10;    // b10 (정렬 셋, 뷰마다의 view 행렬. 프레임에 한 번)
constexpr uint32_t kCBSlotParticleSortStep = 11;    // b11 (정렬 단계 셋, (k, j). 처음에 한 번 만들고 바꾸지 않음)

// ---- 디퍼드·클러스터드·SSAO (docs/features/deferred-clustered-ssao/deferred-clustered-ssao-record.html) ----
// G-buffer 셋 (뷰마다, 디퍼드 라이팅 PS): t23 깊이 + t25~t28 G-buffer + t29 SSAO 결과 + t32 GB4.
// t23 은 파티클 깊이 셋과 같은 레지스터지만 두 셋이 한 PSO 에 같이 묶이지 않으므로 겹치지 않음
// (같은 "씬 깊이" 라 번호를 맞춤).
constexpr uint32_t kSRVSlotGBuffer0 = 25;   // t25 GB0 R8G8B8A8_UNORM_SRGB: rgb = albedo, a = 재질 AO
constexpr uint32_t kSRVSlotGBuffer1 = 26;   // t26 GB1 R16G16B16A16_FLOAT: xy = 셰이딩 노멀(옥타헤드럴), zw = 기하 노멀(옥타헤드럴)
constexpr uint32_t kSRVSlotGBuffer2 = 27;   // t27 GB2 R8G8B8A8_UNORM_SRGB: rgb = F0, a = 거칠기 (알파는 sRGB 변환 없음)
constexpr uint32_t kSRVSlotGBuffer3 = 28;   // t28 GB3 R8G8B8A8_UNORM: r = 금속성, g = F90, b = 클리어코트, a = 코팅 거칠기
constexpr uint32_t kSRVSlotSsao = 29;       // t29 SSAO 결과 R8_UNORM (G-buffer 셋 = 라이팅이 읽음, SSAO 블러 셋 = 블러 입력)
// 캐릭터 재질 (docs/features/character-materials/character-materials-plan.html 4.9).
// t32 이상은 kMaxSrvRegister 를 48 로 올려서 씀.
constexpr uint32_t kSRVSlotGBuffer4 = 32;          // t32 GB4 R8G8B8A8_UNORM: r = 셰이딩 모델 ID ÷ 255, gba = 모델마다 다름 (GBuffer.hlsli). G-buffer 셋·SSS 셋
constexpr uint32_t kSRVSlotDetailNormal = 33;      // t33 (재질, 디테일 노멀 맵. 비면 평평한 노멀)
constexpr uint32_t kSRVSlotDetailMask = 34;        // t34 (재질, R = 디테일 섞는 정도. 비면 흰색)
constexpr uint32_t kSRVSlotHeight = 35;            // t35 (재질, R = 패럴랙스 높이. 비면 회색 0.5)
constexpr uint32_t kSRVSlotHairDirection = 36;     // t36 (재질, 가닥 방향 맵. 비면 흰색 — 셰이더가 +V 를 씀)
constexpr uint32_t kSRVSlotSubsurface = 37;        // t37 (재질, R = 피부 SSS 세기 / 머리카락 투과 세기. 비면 흰색)
// 클러스터 (프레임 셋, 뷰마다 다시 올림): 클러스터마다 (조명 목록 시작, 개수), 그리고 조명 번호 목록.
constexpr uint32_t kSRVSlotClusterGrid = 30;     // t30 StructuredBuffer<uint2>, kClusterCount 개
constexpr uint32_t kSRVSlotClusterLights = 31;   // t31 StructuredBuffer<uint>, 조명 번호 (t15 인덱스)
constexpr uint32_t kCBSlotSsao = 12;             // b12 SSAO 파라미터 + 커널 (SSAO 셋, 프레임에 한 번)
// 피부 SSS 셋 (Layout_Sss, 뷰마다 가로·세로 두 벌).
// 설계: docs/features/character-materials/character-materials-plan.html 4.7.
// 슬롯: b0, b4 SssConstants, t13 입력, t23 깊이, t25 GB0 (알베도), t32 GB4.
// b4·t13 은 후처리 셋과 같은 번호지만 두 셋이 한 패스에 같이 묶이지 않음.
constexpr uint32_t kCBSlotSss = 4;               // b4 SssConstants (패스마다 올림 — 가로·세로)
// 피사계 심도 (docs/features/dof/dof-plan.html, Graphics/RendererDof.cpp, Shaders/Dof.hlsli).
// 컴퓨트 다섯 패스, 패스마다 쓰는 슬롯만 선언한 레이아웃
// (Layout_DofFocus·Prepare·Tile·Gather·Composite).
// b0 PerFrame, b4 DofConstants, t13 hdr, t23 깊이는 다른 셋과 같은 번호.
constexpr uint32_t kCBSlotDof = 4;              // b4 DofConstants (패스마다 올림)
constexpr uint32_t kSRVSlotDofHalf = 38;        // t38 반해상도 색 + 부호 있는 CoC 반경 (타일 패스는 입력 = 반해상도 또는 타일)
constexpr uint32_t kSRVSlotDofTile = 39;        // t39 넓힌 타일 (x = 앞 최대 반경, y = 뒤 최대 반경)
constexpr uint32_t kSRVSlotDofNear = 40;        // t40 앞 필드 (rgb + 덮임 알파)
constexpr uint32_t kSRVSlotDofFar = 41;         // t41 뒤 필드 (rgb + 가중치 합)
constexpr uint32_t kSRVSlotDofFocus = 42;       // t42 초점 버퍼 StructuredBuffer<float4> (x = 지금 초점 거리 S, y = 목표)
constexpr uint32_t kUAVSlotDofOutput = 0;       // u0 그 패스의 출력 텍스처
constexpr uint32_t kUAVSlotDofOutput2 = 1;      // u1 모으기 패스의 두 번째 출력 (뒤 필드)
constexpr uint32_t kUAVSlotDofFocus = 2;        // u2 초점 버퍼 (초점 패스만 씀)
// 화면 공간 반사 (Graphics/RendererSsr.cpp, Shaders/Ssr.hlsli).
// 설계: docs/features/puddle-water/puddle-water-plan.html.
//   추적 컴퓨트 셋 (Layout_SsrTrace)       b0, b4, t23 깊이, t26·t27·t28·t32 G-buffer, t13 hdr, u0 ssrColor.
//   합성 PS 의 셋 2 (Layout_SsrComposite)  b4, t44 ssrColor.
// b4 는 프레임·G-buffer 셋에 없어 합성 패스에서 겹치지 않음.
constexpr uint32_t kCBSlotSsr = 4;              // b4 SsrConstants (뷰마다 한 번)
constexpr uint32_t kSRVSlotSsrColor = 44;       // t44 ssrColor (rgb = 반사 색, a = 신뢰도)
constexpr uint32_t kUAVSlotSsrColor = 0;        // u0 추적 출력
// TSR 식 시간 누적·업스케일 (Graphics/RendererTsr.cpp, Shaders/Tsr.hlsli). 컴퓨트 둘 + 깊이 PS 하나.
// 설계: docs/features/tsr/tsr-plan.html.
//   준비 (Layout_TsrPrepare)     b0, b4, t13 hdr, t23 깊이, t7 속도, t0 불투명 사본,
//                                u0 재구성 깊이 (이번), u1 재구성 깊이 (다음 프레임 몫, 지움),
//                                u2 잠금 밝기, u3 거친 밝기 (렌더/8), u4 반응 마스크.
//   누적 (Layout_TsrAccumulate)  b0, b4, t13 hdr, t23 깊이, t7 속도, t24 히스토리 (지난),
//                                t0 메타 (지난), t1 재구성 깊이, t2 잠금 밝기, t3 거친 밝기, t4 반응 마스크,
//                                s6 선형 Clamp, u0 히스토리 (이번), u1 메타 (이번), u2 출력 hdr.
//   깊이 (Layout_TsrDepth)       b4, t23 깊이 — 렌더 스케일 < 1 일 때 출력 크기 깊이를 만드는 풀스크린 PS (SV_Depth).
// 컴퓨트 둘과 깊이 PS 모두 저마다 자기 셋 하나만 묶으므로 다른 셋과 레지스터가 겹치지 않음
// (t0~t4 는 재질 슬롯이지만 재질 셋과 같이 꽂히지 않음).
constexpr uint32_t kCBSlotTsr = 4;              // b4 TsrConstants
constexpr uint32_t kSRVSlotTsrAux0 = 0;         // t0 준비: 불투명 사본 / 누적: 지난 메타
constexpr uint32_t kSRVSlotTsrReconDepth = 1;   // t1 재구성 깊이 (R32_UINT)
constexpr uint32_t kSRVSlotTsrLockLuma = 2;     // t2 잠금 밝기 (R16F, 렌더 크기)
constexpr uint32_t kSRVSlotTsrCoarseLuma = 3;   // t3 거친 밝기 (R16F, 렌더/8)
constexpr uint32_t kSRVSlotTsrReactive = 4;     // t4 반응 마스크 (R8, 렌더 크기)
// GPU 클러스터 비닝 (컴퓨트, docs/features/deferred-clustered-ssao/gpu-cluster-binning-record.html).
// 셋 하나 (Layout_ClusterBin, 뷰마다 한 벌).
constexpr uint32_t kCBSlotClusterBin = 13;          // b13 ClusterBinConstants (뷰마다 Dynamic 한 벌, 프레임에 한 번)
constexpr uint32_t kSRVSlotLightBounds = 7;         // t7 조명 경계 구 (월드, float4 — t15 와 같은 번호. w ≤ 0 은 방향광·빛 없음). 비닝 셋 전용
constexpr uint32_t kUAVSlotClusterViewBounds = 0;   // u0 경계 구를 이 뷰의 뷰 공간으로 옮긴 것 (float4)
constexpr uint32_t kUAVSlotClusterTileCounts = 1;   // u1 타일마다 조명 수 (uint × kClusterTileCount, 통계·디버그용)
constexpr uint32_t kUAVSlotClusterTileMasks = 2;    // u2 타일마다 조명 비트마스크 (비트 j = 조명 w·32 + j). 타일 t 는 [t · tileStride, …) — 고정 간격
constexpr uint32_t kUAVSlotClusterGrid = 3;         // u3 = 프레임 셋 t30 (GPU 경로의 버퍼)
constexpr uint32_t kUAVSlotClusterLights = 4;       // u4 = 프레임 셋 t31 (GPU 경로의 버퍼)
constexpr uint32_t kUAVSlotClusterStats = 5;        // u5 통계 (uint × kClusterStatCount). 메인 뷰 것만 CPU 로 읽음

// ---- 속도 버퍼 · 모션 블러 · TAA (docs/features/velocity-motionblur-taa/velocity-motionblur-taa-plan.html) ----
constexpr uint32_t kCBSlotPrevSkin = 13;   // b13 (오브젝트 셋, VS). 지난 프레임 스키닝 팔레트 (SkinConstants 와 같은 배치). kCBSlotClusterBin 과 같은 번호지만 그쪽은 CS 비닝 셋 전용이라 한 패스에 같이 묶이지 않음
// 시간 셋 (Layout_Temporal, 뷰마다): b0, b4, t13 입력, t23 깊이, t7 속도, t24 히스토리, s6.
// 속도 디버그·모션 블러·TAA PS.
// 번호를 정할 때 RHI 의 SRV 레지스터 상한이 t31 이어서 (지금은 t47) 빈 자리 t7 을 쓰고,
// 히스토리는 파티클 정렬 셋(CS 전용)의 t24 를 같이 씀 — 두 셋이 한 패스에 함께 묶이지 않으므로 겹치지 않음
// (t23 을 파티클·G-buffer·SSAO 셋이 같이 쓰는 것과 같음).
constexpr uint32_t kSRVSlotVelocity = 7;   // t7 속도 R16G16_FLOAT: uv(현재) − uv(이전), 지터 없음. kSRVSlotLightBounds(CS 비닝 셋)와 같은 번호, 같은 패스에 묶이지 않음
constexpr uint32_t kSRVSlotHistory = 24;   // t24 TAA 히스토리 R16G16B16A16_FLOAT (지난 프레임 결과)

// ---- Gerstner 바다 (docs/features/ocean-gerstner/ocean-gerstner-plan.html) ----
// b9 (오브젝트 셋, VS·PS). 바다 VS·PS(Ocean*Shader)만 읽고 다른 셰이더는 선언하지 않음.
// kCBSlotParticleCollision(CS 충돌 셋)과 같은 번호지만 그쪽은 컴퓨트 전용이라 한 패스에 같이 묶이지 않음
// (b13 을 PrevSkin·ClusterBin 이 같이 쓰는 것과 같은 규칙).
// SM 5.0 은 b0~b13 까지라 빈 번호가 없음.
constexpr uint32_t kCBSlotOcean = 9;
constexpr uint32_t kMaxOceanWaves = 8;   // Shaders/Ocean.hlsli 의 MAX_OCEAN_WAVES 와 같아야 함

// ---- 게임 UI 캔버스 (docs/features/ui-canvas/ui-canvas-plan.html) ----
// UI 패스는 자기 레이아웃 둘만 묶음 (셋 0 = { b4 UI 상수, s0 }, 셋 1 = { t0 텍스처 }).
// 번호는 후처리 b4·재질 t0/s0 과 같지만 한 패스에 같이 묶이지 않음 (b9·b13 공유와 같은 규칙).
// 샘플러를 텍스처 셋에서 뺀 이유: D3D12 는 샘플러가 든 셋마다 샘플러 힙 칸을 따로 씀.
constexpr uint32_t kCBSlotUI = 4;
constexpr uint32_t kSRVSlotUITexture = 0;

// ---- 비 (docs/features/rain/rain-plan.html) ----
// t24 (프레임 셋, VS·PS): 차폐 맵 (위에서 내려다본 깊이, D32 의 R32 뷰).
// 빗줄기 VS 가 빗방울을, 재질 PS 가 젖음을 판정함.
// t24 는 TAA 히스토리(시간 셋)·파티클 정렬 개수(정렬 셋, CS)와 같은 번호지만
// 두 셋은 프레임 셋과 한 패스에 같이 묶이지 않음.
// b8 (비 셋 Layout_Rain, VS·PS): 빗줄기·튐 상수.
// 파티클 이미터 b8 과 같은 번호지만 같은 패스에 묶이지 않음 (b9·b13 공유와 같은 규칙).
// t0·s0 (비 셋, PS): 튐 플립북 아틀라스와 선형 Clamp 샘플러 (Rain::splashMode = 1·2).
// 플립북이 아닌 물방울 방식이면 흰 텍스처가 꽂혀 있고 읽지 않음.
// 재질 t0/s0·UI t0 과 같은 번호지만 비 패스는 재질·UI 셋을 묶지 않음.
constexpr uint32_t kSRVSlotRainOcclusion = 24;
constexpr uint32_t kCBSlotRain = 8;
constexpr uint32_t kSRVSlotRainSplash = 0;
constexpr uint32_t kSamplerSlotRainSplash = 0;
// 웅덩이 파동 (Graphics/RendererRainWaves.cpp). 높이장 시뮬레이션 컴퓨트 두 패스.
// 설계: docs/features/puddle-water/puddle-water-plan.html.
// t43 (프레임 셋, PS): 기울기·높이 (r·g = 높이 기울기 ∂h/∂x·∂h/∂z, b = 높이 m).
// 파동이 없으면 흰 텍스처를 꽂음 (내장 2D 에 검은 것이 없음 — b0 rainWave.w = 0 이라 읽지 않음).
// 시뮬레이션 셋 (Layout_RainWaveSim): b0, b4 RainWaveConstants, t45 지금 높이 h[n], t46 지난 높이 h[n−1],
//   u0 다음 높이 h[n+1].
// 기울기 셋 (Layout_RainWaveSlope): b4, t45 최신 높이, u0 기울기·높이.
// b4 는 피사계 심도·SSR 과 같은 번호지만 같은 패스에 묶이지 않음.
constexpr uint32_t kSRVSlotRainWave = 43;
constexpr uint32_t kCBSlotRainWave = 4;
constexpr uint32_t kSRVSlotRainWaveCurrent = 45;
constexpr uint32_t kSRVSlotRainWavePrevious = 46;
constexpr uint32_t kUAVSlotRainWave = 0;
constexpr uint32_t kMaxRainWaveFeet = 32;   // 한 걸음에 올리는 발 수 상한 (넘으면 카메라에 가까운 것부터)

// ---- 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html, Graphics/RendererReflectionProbe.cpp) ----
// t47 (프레임 셋, PS): 프로브 큐브 배열 TextureCubeArray
//   (큐브 kMaxReflectionProbes 개, kProbeResolution², 밉 kProbeMips, RGBA16F).
//   rgb = 장면 색 × 하늘 마스크, a = 하늘 마스크 (1 = 물체, 0 = 하늘).
//   환경 샘플러 s5 로 읽음. 프로브가 없으면 1² 검은 배열.
// 복사 셋 (Layout_ProbeCopy, 컴퓨트): b4 ProbeConstants, t0 캡처 hdr, t1 캡처 깊이,
//   u0 원본 큐브의 밉 하나 (RWTexture2DArray, 면 6).
// 프리필터 셋 (Layout_ProbePrefilter, 컴퓨트): b4, t0 원본 큐브 (TextureCube), s0 선형 Clamp,
//   u0 배열의 밉 하나 (모든 면).
// b4 는 피사계 심도·SSR·파동과 같은 번호, t0·t1·s0 은 재질 셋과 같은 번호지만 같은 패스에 묶이지 않음.
constexpr uint32_t kSRVSlotReflectionProbes = 47;
constexpr uint32_t kCBSlotProbe = 4;
constexpr uint32_t kSRVSlotProbeSource = 0;
constexpr uint32_t kSRVSlotProbeDepth = 1;
constexpr uint32_t kSamplerSlotProbe = 0;
constexpr uint32_t kUAVSlotProbe = 0;
constexpr uint32_t kMaxReflectionProbes = 8;   // b0 에 올리는 프로브 수 상한 = 배열의 큐브 수. ReflectionProbe.hlsli 의 같은 이름과 같아야 함
constexpr uint32_t kProbeResolution = 128;     // 면 한 변 (텍셀)
constexpr uint32_t kProbeMips = 8;             // 128 → 1. 밉 m 의 거칠기 = m / (kProbeMips − 1)
constexpr uint32_t kProbeSamples = 64;         // 프리필터 GGX 표본 수 (밉 1 이상)

// ---- 디퍼드 데칼 (docs/features/decal/decal-plan.html, Graphics/RendererDecal.cpp, Shaders/Decal.hlsli) ----
// 데칼 장면 셋 (Layout_DecalScene, 뷰마다, PS):
// t23 깊이, t26 GB1 (기하 노멀), t32 GB4 (셰이딩 모델), t33 GB2.a 복사본.
// t23·t26·t32 는 G-buffer 셋과 같은 번호·같은 뜻이고 (G-buffer 셋은 데칼 패스에 꽂히지 않음),
// t33 은 G-buffer 셋에 없음.
// 노멀·거칠기 데칼이 보이는 뷰는 t26·t33 이 데칼 전 복사본인 셋을 씀.
// 데칼 복사 셋 (Layout_DecalCopy, 뷰마다, PS): t26 GB1, t27 GB2.
// 데칼 셋 (Layout_Decal, 데칼마다, VS·PS): b3 DecalConstants, t0 기본색, t1 노멀, t2 금속성-거칠기, s0 재질 샘플러.
// 재질 셋과 같은 번호지만 재질 셋은 데칼 패스에 꽂히지 않음.
constexpr uint32_t kCBSlotDecal = 3;
constexpr uint32_t kSRVSlotDecalRoughness = 33;   // t33 데칼 장면 셋: GB2.a 복사본 (재질 셋의 디테일 노멀과 같은 번호 — 같은 패스에 묶이지 않음)
// 스텐실 비트 0x02 = "데칼을 받지 않음" (4단계). G-buffer 패스의 모든 PSO 가 이 비트만 씀 —
// 스키닝 메시 (캐릭터) 는 1 (Replace, 참조값 0x02), 나머지는 0 (Zero).
// 데칼 PSO 는 이 비트가 0 인 픽셀만 그림 (Equal, 참조값 0). 외곽선은 비트 0x01 만 씀 (RendererOutline.cpp).
constexpr uint8_t kStencilNoDecal = 0x02;
constexpr uint32_t kMaxDecalsPerView = 256;   // 뷰마다 그리는 데칼 수 상한 (절두체 컬링 뒤). 넘으면 경고 한 번, 런타임 풀의 오래된 칸 → sortOrder 큰 것 순으로 버림

// ---- 검 궤적 (docs/features/sword-trail/sword-trail-plan.html, Shaders/Trail.hlsli) ----
// b8 (궤적 셋 Layout_Trail, VS·PS): 궤적 하나의 상수. 파티클·비 b8 과 같은 번호지만 같은 패스에 묶이지 않음.
// t21 (궤적 셋, VS): 단면 배열 StructuredBuffer<TrailSection> (Dynamic, 궤적마다 프레임에 한 번). 파티클 t21 과 같은 규칙.
constexpr uint32_t kCBSlotTrail = 8;
constexpr uint32_t kSRVSlotTrailSections = 21;

// ---- 선택 외곽선 (docs/features/rhi-features/rhi-features-plan.html 2단계) ----
// b4 (외곽선 셋 Layout_Outline, VS·PS).
// 후처리 b4·UI b4 와 같은 번호지만 한 패스에 같이 묶이지 않음 (b9·b13 공유와 같은 규칙).
// D3D11 의 상수 버퍼 슬롯은 b0~b13 열네 개뿐이고 모두 어떤 셋이 쓰고 있어서,
// 외곽선 패스가 묶지 않는 번호 중 "패스 파라미터" 자리인 b4 를 씀.
constexpr uint32_t kCBSlotOutline = 4;

// ---- 인스턴싱 (docs/features/rhi-features/rhi-features-plan.html 3단계) ----
// t21 (오브젝트 셋, VS): 오브젝트마다 행렬 3 개 (InstanceData, m_objects 순서).
// 인스턴스 VS 변형(INSTANCED)만 읽음 — 인스턴스 단위 정점 속성(슬롯 1, INSTANCE)의 값이 이 버퍼의 원소 번호임.
// 파티클 그리기 셋의 t21 과 같은 번호지만 파티클 패스는 오브젝트 셋을 묶지 않음.
constexpr uint32_t kSRVSlotInstances = 21;

// ---- GPU 컬링 (docs/features/rhi-features/rhi-features-plan.html 4단계) ----
// 컴퓨트 두 패스(리셋·컬링)가 같이 쓰는 셋 하나 (Layout_InstanceCull, Shaders/InstanceCull.hlsli). 메인 뷰의 인스턴스 배치만.
constexpr uint32_t kCBSlotInstanceCull = 0;        // b0 InstanceCullConstants (절두체 평면, 개수). 그래픽스 b0(프레임)과 번호만 같고 이 셋은 CS 전용
constexpr uint32_t kSRVSlotCullCandidates = 0;     // t0 StructuredBuffer<CullCandidate> (Dynamic) — 배치에 든 항목 전부 (컬링 전)
constexpr uint32_t kSRVSlotCullBatches = 1;        // t1 StructuredBuffer<CullBatch> (Dynamic) — 배치마다 드로우 인자 원본
constexpr uint32_t kUAVSlotCullArgs = 0;           // u0 RWByteAddressBuffer 간접 인자 (배치마다 20 B = D3D12_DRAW_INDEXED_ARGUMENTS)
constexpr uint32_t kUAVSlotCullStream = 1;         // u1 RWByteAddressBuffer 인스턴스 스트림 (uint 오브젝트 번호). 그리기 때는 슬롯 1 정점 버퍼
constexpr uint32_t kInstanceCullGroupSize = 64;    // 두 CS 의 numthreads (Shaders/InstanceCull.hlsli 의 INSTANCE_CULL_GROUP_SIZE)
constexpr uint32_t kCullArgsStride = 20;           // 배치 하나의 인자 바이트 {IndexCount, InstanceCount, StartIndex, BaseVertex, StartInstance}

// ---- 가림 컬링 (2단계 Hi-Z, Graphics/RendererOcclusion.cpp, Shaders/Occlusion.hlsli) ----
// 컬링 셋 (Layout_OcclusionCull): b0, t0·t1·u0·u1 은 위 GPU 컬링과 같은 번호, u2 미룬 후보 표시, u3 깊이 피라미드.
// 피라미드 셋 (Layout_HiZBuild): b0, t23 깊이, u0 피라미드.
constexpr uint32_t kUAVSlotOcclusionFlags = 2;
constexpr uint32_t kUAVSlotOcclusionHiZ = 3;
constexpr uint32_t kUAVSlotHiZOut = 0;
constexpr uint32_t kSamplerSlotUI = 0;
constexpr uint32_t kMaxUICanvases = 32;   // Shaders/UI.hlsli 의 MAX_UI_CANVASES, UI/UIDrawList.h 의 kUIMaxCanvases 와 같아야 함

// 클러스터 격자. Shaders/Clusters.hlsli 의 CLUSTER_X/Y/Z 와 같아야 함. 16:9 화면에서 타일이 거의 정사각형.
constexpr uint32_t kClusterGridX = 16;
constexpr uint32_t kClusterGridY = 9;
constexpr uint32_t kClusterGridZ = 24;
constexpr uint32_t kClusterCount = kClusterGridX * kClusterGridY * kClusterGridZ;   // 3456
constexpr uint32_t kClusterTileCount = kClusterGridX * kClusterGridY;               // 144 (화면 타일, 1단계 비닝의 단위)
// u5 통계 칸. ClusterBin.hlsli 의 STAT_* 와 같아야 함.
enum ClusterStat : uint32_t
{
	ClusterStat_Refs,
	ClusterStat_MaxLights,
	ClusterStat_Overflow,
	ClusterStat_TileRefs,
	ClusterStat_TileMaxLights,
	ClusterStat_Count
};
constexpr uint32_t kClusterStatCount = 8;   // 버퍼 크기 (32 바이트). 앞 ClusterStat_Count 칸만 씀
constexpr uint32_t kMaxSsaoSamples = 32;    // b12 커널 배열 크기. Ssao.hlsli 의 MAX_SSAO_SAMPLES
constexpr uint32_t kMaxSssSamples = 25;     // 피부 SSS 블러 커널 배열 크기. SssBlurPixelShader.hlsl 의 MAX_SSS_SAMPLES

// 정렬 길이: capacity 이상인 가장 작은 2 의 거듭제곱 (최소 64).
// ParticleSort.hlsli 의 ParticleSortCount 와 같은 식.
constexpr uint32_t ParticleSortCount(uint32_t capacity)
{
	uint32_t n = 64;
	while (n < capacity)
	{
		n <<= 1;
	}
	return n;
}
// 파티클 시뮬레이션 셋 u0~u5 (Shaders/ParticleSim.hlsli 와 같은 순서)
constexpr uint32_t kUAVSlotParticles = 0;              // u0 RWStructuredBuffer<Particle>
constexpr uint32_t kUAVSlotParticleDead = 1;           // u1 사망 목록 (uint)
constexpr uint32_t kUAVSlotParticleAliveIn = 2;        // u2 지난 프레임 생존 목록 (uint)
constexpr uint32_t kUAVSlotParticleAliveOut = 3;       // u3 이번 프레임 생존 목록 (uint)
constexpr uint32_t kUAVSlotParticleCounters = 4;       // u4 개수 (uint × kParticleCounterCount)
constexpr uint32_t kUAVSlotParticleArgs = 5;           // u5 간접 인자 (RWByteAddressBuffer)
constexpr uint32_t kParticleCounterCount = 8;          // Particle.hlsli 의 kParticleCounterCount
constexpr uint32_t kParticleArgsDrawOffset = 0;        // 바이트. {정점 6, 생존 수, 0, 0} — DrawInstancedIndirect
constexpr uint32_t kParticleArgsDispatchOffset = 16;   // 바이트. {그룹 수, 1, 1} — 시뮬레이션의 DispatchIndirect
constexpr uint32_t kParticleArgsSize = 32;             // 16 + 12 를 16 의 배수로
constexpr uint32_t kParticleStride = 32;               // Particle.hlsli 의 struct Particle (float3 위치 + 나이, float3 속도 + 수명)
constexpr uint32_t kMaxSkinJoints = 256;               // 팔레트 크기. 정점의 조인트 번호가 uint8 이라 이보다 클 수 없음 (Mesh.hlsli 의 MAX_JOINTS)

constexpr uint32_t kSamplerSlotPost = 6;          // s6 (후처리 셋, 선형 Clamp. 블룸 축소·확대와 TAA·TSR 히스토리 읽기가 씀. 후처리 패스는 프레임 셋을 바인딩하지 않으므로 s4·s5 와 겹치지 않음)
constexpr uint32_t kSamplerSlotMaterial = 0;      // s0 (재질)
constexpr uint32_t kSamplerSlotShadow = 4;        // s4 (프레임, 비교 샘플러)
constexpr uint32_t kSamplerSlotEnvironment = 5;   // s5 (프레임, 큐브맵용 선형 Clamp)


struct alignas(16) PerFrameConstants
{
	DirectX::XMFLOAT4X4 view;
	DirectX::XMFLOAT4X4 proj;
	DirectX::XMFLOAT4X4 viewProj;
	DirectX::XMFLOAT3 cameraPosition;
	float time;
	DirectX::XMFLOAT4 shadowParams;   // x = 1/맵 크기, y = 깊이 바이어스, z = 세기(0..1), w = 사용 여부
	DirectX::XMFLOAT4 debugParams;    // x = 디버그 뷰 (0 조명, 1 알베도, 2 노멀 … 전체는 Renderer.h 의 debugView), y = 깊이 범위
	// 환경광(IBL). x = 세기, y = 반사 큐브(t11)의 밉 수, z = 확산 조도 큐브(t10)를 읽을 밉,
	// w = 환경 큐브가 있음(1) / 없음(0, ambientColor 로 대체)
	DirectX::XMFLOAT4 environmentParams;
	// 출력. x = 노출(최종 색에 곱함), y = ACES 톤매핑(1) / 끔(0), z = BRDF LUT(t12) 있음(1) / 해석적 근사(0),
	// w = 낙뢰 번쩍임의 하늘 배율 − 1 (없으면 0).
	// HDR: x, y 는 톤 패스(TonemapPixelShader)가 읽음. 톤 패스의 Layout_Post 가 이 b0 를 그대로 다시 씀.
	DirectX::XMFLOAT4 outputParams;
	// 노말 섀도. x = 노말맵이 그림자 UV 를 미는 배율 (에디터의 Normal offset).
	// y = 스페큘러 AA 분산 σ² (0 = 끔), z = 스페큘러 AA 상한 κ, w = 미사용
	DirectX::XMFLOAT4 shadowExtra;
	// IBL 색 배율. xyz = 확산 조도·반사 프리필터에 곱할 RGB (기본 1,1,1), w = 미사용
	DirectX::XMFLOAT4 iblTint;
	// ---- 아래는 디퍼드·클러스터드·SSAO 가 씀. 모두 "이 뷰" 기준이라 미리보기 패스에서 다시 올림 ----
	// viewProj 의 역행렬 (전치). 깊이 + 화면 위치 → 월드 위치 복원 (GBuffer.hlsli 의 ReconstructWorldPosition).
	DirectX::XMFLOAT4X4 invViewProj;
	// x, y = 이 뷰의 렌더 타깃 크기 (픽셀), z, w = 그 역수. SV_Position → UV, 클러스터 타일 계산.
	DirectX::XMFLOAT4 screenParams;
	// 클러스터드 라이팅. x = 켜짐(1)/꺼짐(0), y = 원근(1)/직교(0), z = near, w = far (이 뷰의 카메라)
	DirectX::XMFLOAT4 clusterParams;
	// 깊이 → z 슬라이스: slice = floor(f(z) · x + y). 원근은 f = log2 (지수 분할), 직교는 f(z) = z (균등 분할).
	// zw = 미사용
	DirectX::XMFLOAT4 clusterDepth;
	// SSAO. x = 켜짐(이번 뷰에 SSAO 결과가 있음), y = 합치는 방식 (0 = min(재질 AO, SSAO), 1 = 곱),
	// z = 머리카락 디더 알파 켬, w = 피부 투과 두께 배율 (0 = 끔)
	DirectX::XMFLOAT4 aoParams;
	// ---- 속도 버퍼 · TAA. 모두 "이 뷰" 기준 (뷰마다 지난 프레임 행렬을 따로 가짐 — Renderer::TemporalState) ----
	// 이번 프레임 viewProj, 지터 없음 (전치). 위의 proj·viewProj·invViewProj 는 TAA 가 켜지면 지터가 들어간 값이고,
	// 속도는 지터 없는 두 행렬로 계산함 — 지터가 속도에 들어가면 정지 화면에서도 속도가 0 이 아님.
	DirectX::XMFLOAT4X4 unjitteredViewProj;
	// 지난 프레임 viewProj, 지터 없음 (전치).
	// 이 뷰에 지난 프레임이 없으면 (첫 프레임·리사이즈·리셋) unjitteredViewProj 와 같음.
	DirectX::XMFLOAT4X4 prevUnjitteredViewProj;
	// x, y = 이번 지터 (NDC), z = 이 뷰의 TAA 히스토리가 유효(1)/아님(0),
	// w = 프레임 번호 % 8 (TSR 배율 < 1 이면 지터 위상과 다름)
	DirectX::XMFLOAT4 temporalParams;
	// ---- 비 (docs/features/rain/rain-plan.html, Shaders/Rain.hlsli). 비가 없으면 모두 0 → 젖음·디버그 뷰 18 이 아무것도 하지 않음 ----
	// x = 빗줄기 세기 0..1, y = 젖음 (보간된 값) 0..1, z = 차폐 맵 있음(1)/없음(0), w = 비 시간 (초, 1000 s 로 감음. 물결)
	DirectX::XMFLOAT4 rainParams;
	// 차폐 맵의 xz: x, y = 맵 최소 모서리의 월드 x, z, z = 1 / 한 변 (1/m), w = 텍셀 크기 (m)
	DirectX::XMFLOAT4 rainMapXZ;
	// 차폐 맵의 높이: x = 맵 윗면 y (직교 카메라 위치), y = 깊이 범위 (m, 깊이 1 = 윗면 − 범위),
	// z = 높이 비교 여유 (m), w = 해상도 (텍셀)
	DirectX::XMFLOAT4 rainMapY;
	// 젖은 표면 (3단계): x = 물결 켬 (0 = 끔), y = 웅덩이 양 0..1,
	// z = 링이 생기는 칸 비율 (min(maxDrops / 20000, 1) × 세기),
	// w = 물결이 이웃 칸까지 봄 (1 = 칸 2×2, 0 = 자기 칸만. 링 반지름 + 반폭이 칸의 0.4 를 넘을 때 1)
	DirectX::XMFLOAT4 rainSurface;
	// 물결 링 모양 (Rain::ripple*, CPU 가 자르고 칸 단위로 바꿈):
	// x = 링 단면 배율 π / 반폭 (1/칸), y = 최대 반지름 (칸),
	// z = 주기 / 다 퍼지는 시간 (≥ 1), w = 노멀 기울기 배율 (0.35 × rippleStrength)
	DirectX::XMFLOAT4 rainRipple;
	// 웅덩이 파동 (Rain::wave*, RendererRainWaves.cpp):
	// x, y = 파동 격자 최소 모서리의 월드 x, z, z = 1 / 격자 한 변 (1/m),
	// w = 기울기 배율 (Rain::waveStrength). 파동이 없으면 모두 0 → 재질 PS 가 t43 을 읽지 않음
	DirectX::XMFLOAT4 rainWave;
	// 지붕 밑 바닥 (Rain::shelter*): x = 경계 상자 평균의 격자 간격 s (m, 0 = 딱 끊김),
	// y = 1 / s, z = 최소 비 맞음 (shelterDamp), w = 경계 노이즈 주파수 (1/m)
	DirectX::XMFLOAT4 rainShelter;
	// ---- 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html, Shaders/ReflectionProbe.hlsli) ----
	// x = 프로브 수 (0 = 없음 → 셰이더가 t47 을 읽지 않음. 캡처 뷰도 0), y = 최대 밉 (kProbeMips − 1), zw = 미사용
	DirectX::XMFLOAT4 probeParams;
	// 프로브마다 float4 셋 (상자 부피가 작은 순): [3i] = 투영 상자 최소 xyz + 섞임 거리,
	// [3i+1] = 상자 최대 xyz + 세기, [3i+2] = 찍은 자리 xyz + 배열의 큐브 번호
	DirectX::XMFLOAT4 probeData[3 * kMaxReflectionProbes];
	// ---- 안개 (Scene/FogSettings.h, Shaders/Fog.hlsli) ----
	// fogColor rgb = 색, a = 밀도. fogParams x = 높이 감쇠, y = 기준 높이, z = 시작 거리, w = 상한.
	// fogSky x = 하늘 거리, y = 반투명이 스스로 안개를 받음
	DirectX::XMFLOAT4 fogColor;
	DirectX::XMFLOAT4 fogParams;
	DirectX::XMFLOAT4 fogSky;
};

// b4 ProbeConstants — 프로브 복사·프리필터 컴퓨트
// (Shaders/ProbeCopyComputeShader.hlsl, ProbePrefilterComputeShader.hlsl). 디스패치마다 올림.
struct alignas(16) ProbeConstants
{
	uint32_t face;         // 복사: 쓰는 면 0..5
	uint32_t mip;          // 쓰는 밉
	uint32_t size;         // 쓰는 밉의 한 변 (텍셀)
	uint32_t firstSlice;   // 복사: 원본 블록 한 변 (2^mip). 프리필터: 배열에서 이 프로브의 첫 장 (6 × 큐브 번호)
	float roughness;       // 프리필터: 이 밉의 거칠기 (mip / (kProbeMips − 1))
	float sampleCount;     // 프리필터: GGX 표본 수
	float sourceTexelSolidAngle;   // 프리필터: 원본 밉 0 텍셀 하나의 입체각 4π / (6 · 한 변²)
	float sourceMaxLod;            // 프리필터: 원본 큐브의 최대 밉
};

// b3 DecalConstants — 데칼 하나 (Shaders/Decal.hlsli 의 cbuffer Decal).
// 데칼마다 Dynamic 버퍼 하나, 프레임에 한 번 올림 (PrepareDecals).
struct alignas(16) DecalConstants
{
	DirectX::XMFLOAT4X4 worldToDecal;   // 월드 → 데칼 단위 정육면체 (−0.5 … 0.5). 전치해서 올림 (셰이더는 mul(v, M))
	// 데칼 → 월드의 네 행 (VS 가 상자 정점을 만듦): xyz = 축 X·Y·Z × 상자 길이, 중심. w 칸은 PS 값:
	//   [0].w = edgeFade, [1].w = cos(angleFadeStart), [2].w = cos(angleFadeEnd),
	//   [3].w = 텍셀 하나의 월드 크기 (기본색 텍스처 기준, m)
	DirectX::XMFLOAT4 decalToWorld[4];
	DirectX::XMFLOAT4 color;            // rgb = 기본색 배율 (선형), a = 불투명도
	DirectX::XMFLOAT4 surface;          // x = 금속성, y = 거칠기, z = 노멀 배율, w = 노멀·거칠기 드로우 플래그 (1 = 노멀, 2 = 거칠기, 합)
	DirectX::XMFLOAT4 uvTransform;      // xy = uvTiling, zw = uvOffset
	DirectX::XMFLOAT4 lodOffset;        // x = 노멀 텍스처 밉 보정 log2(기본색 텍셀 / 노멀 텍셀), y = 금속성-거칠기 보정, zw = 미사용
};
static_assert(sizeof(DecalConstants) == 192, "DecalConstants: 192");

// b8 Rain — 빗줄기·튐 (Shaders/Rain.hlsli 의 cbuffer Rain, Layout_Rain).
// 프레임에 한 번 올림 (비가 있을 때만 — 비 셋은 비 패스만 묶음).
// 뷰마다 다른 값 (카메라 위치·픽셀 크기) 은 넣지 않고 셰이더가 뷰마다 다시 올라오는 b0 에서 구함.
struct alignas(16) RainConstants
{
	DirectX::XMFLOAT3 fallOffset;   // 축마다 fmod(velocity_i × t, boxSize_i) (CPU 가 double 로). 빗방울 궤적의 시간 몫
	float boxBelow;                 // 상자에서 카메라 아래 몫 (0..1). 상자 중심 y = 카메라 y + (0.5 − boxBelow) × 높이
	DirectX::XMFLOAT3 boxSize;      // 상자 크기 (m): 가로 2 × areaRadius, 높이 areaHeight
	uint32_t dropCount;             // 이번 프레임 그릴 빗방울 수 (= Draw 정점 수 / 6)
	DirectX::XMFLOAT3 velocity;     // 빗방울 속도 (m/s): (wind.x, −fallSpeed, wind.z)
	float streakLength;             // 빗줄기 길이 (m)
	DirectX::XMFLOAT3 color;        // color × brightness (선형 HDR)
	float streakWidth;              // 빗줄기 폭 (m)
	float nearFade;                 // 카메라 근접 페이드 거리 (m)
	float softDistance;             // 장면 깊이와 가까우면 흐려지는 거리 (m)
	uint32_t seed;                  // 빗방울 해시 씨앗
	uint32_t splashCount;           // 이번 프레임 그릴 튐 쿼드 수 = 물방울 2 × (splashGrid² × splashFarDrops + splashNearGrid² × (splashNearDrops − splashFarDrops)) + 플립북 2 × splashGrid² (방식에 따라 한쪽만)
	uint32_t splashGrid;            // 튐 격자 한 변의 칸 수 (칸 = 물결 칸 0.35 m, 카메라가 든 칸이 가운데)
	float splashRadius;             // 튐이 생기는 원의 반지름 (m, 카메라 xz 중심)
	float splashPeriod;             // 튐 하나의 수명 (초). 물방울을 그리면 가장 높이 튄 물방울이 다시 떨어지는 시간보다 길어야 함
	float splashSize;               // 튐 물방울 하나의 굵기 (m)
	uint32_t splashNearGrid;        // 가까운 격자 한 변의 칸 수 (splashNearRadius 를 덮음. 이 칸들만 물방울을 더 냄)
	float splashNearRadius;         // 이 안의 칸은 물방울 splashNearDrops 개, 밖은 splashFarDrops 개 (m)
	uint32_t splashFarDrops;        // 튐 하나의 물방울 수 (모든 칸)
	uint32_t splashNearDrops;       // 가까운 칸의 물방울 수 (splashFarDrops 이상)
	float splashSpeed;              // 튀는 속도 배율 (Rain::splashSpeed)
	float splashBrightness;         // 물방울 밝기 (rainColor 에 곱함)
	uint32_t splashMode;            // 0 = 물방울, 1 = 플립북 (튐 하나 = 세로 빌보드 하나, 비 셋 t0 의 아틀라스), 2 = 둘 다 (쿼드 번호 = 물방울 구간 + 플립북 구간)
	float splashFlipbookSize;       // 플립북 빌보드 한 변 (m)
	uint32_t splashDropsMin;        // 튐마다 물방울 수를 [splashDropsMin, splashNearDrops] 에서 해시로 고름 (같으면 모두)
	float splashScatter;            // 물방울 방향의 무작위 정도 0..1 (0 = 황금각으로 고르게)
	float splashPad0;
	float splashPad1;
};

// t21 TrailSection — 궤적 단면 하나 (Shaders/Trail.hlsli 의 struct TrailSection).
// 이웃한 두 단면이 사각형 하나(삼각형 2개).
// age 가 음수면 "여기서 새 띠 시작" 표시 — 실제 나이는 −age − 1 (−0 과 구별하려고 1 을 더함).
// 앞 단면과 잇지 않음.
struct TrailSection
{
	DirectX::XMFLOAT3 a;   // 밑동 (월드)
	float age;             // 나이 (초). 새 띠의 첫 단면이면 −(나이 + 1)
	DirectX::XMFLOAT3 b;   // 끝 (월드)
	float birth;           // 줄무늬 좌표: 띠 안 상대 시각 (초) + 띠마다 다른 씨앗 — 무늬가 면에 붙어 있고 큰 값으로 정밀도를 잃지 않게
};

// b8 Trail — 궤적 하나 (Shaders/Trail.hlsli 의 cbuffer Trail, Layout_Trail). 프레임에 한 번 (그리는 궤적만).
struct alignas(16) TrailConstants
{
	DirectX::XMFLOAT3 color;   // 선형 RGB × intensity
	float lifetime;            // 단면 수명 (초, ≥ 0.01)
	DirectX::XMFLOAT3 drift;   // 표류 속도 (m/s, 월드)
	float opacity;             // 0..1
	float headGlow;            // 새 부분 밝기 더하기
	float streaks;             // 칼날 방향 줄무늬 주파수
	float erosion;             // 침식 세기 0..1
	float softDistance;        // 소프트 페이드 거리 (m). 0 = 끔
	float time;                // 궤적 시계를 감은 값 (초) — 노이즈가 흐르는 속도
	uint32_t blendMode;        // 0 가산 (알파 0 을 내보냄), 1 알파 (프리멀티플라이드)
	uint32_t sectionCount;     // 단면 수 (구간 = 단면 수 − 1)
	float padding;
};

// ---- 낙뢰 (docs/features/lightning/lightning-plan.html, Shaders/Lightning.hlsli) ----
// 셋은 궤적과 같은 Layout_Trail (b8 + t21) 을 씀 — 슬롯 구성이 같음. 셰이더가 b8·t21 을 다른 구조로 읽을 뿐.
// t21 LightningPoint — 번개 선의 점 하나. 이웃한 두 점이 사각형 하나. brightness 가 음수면 "여기서 새 줄 시작"
// (실제 밝기 = −brightness − 1). 앞 점과 잇지 않음 — 본줄기 뒤에 가지들을 이어 붙임.
struct LightningPoint
{
	DirectX::XMFLOAT3 position;   // 월드
	float brightness;             // 본줄기 1, 가지는 branchBrightness 에서 끝으로 갈수록 0. 새 줄의 첫 점이면 −(밝기 + 1)
	float progress;               // 선도 진행도 (본줄기 누적 길이 비율, 가지는 출발점 + 가지 누적 길이 ÷ 본줄기 길이)
	float isBranch;               // 1 = 가지
	float padding[2];
};

// b8 Lightning — 번개 하나 (Shaders/Lightning.hlsli 의 cbuffer Lightning). 그리는 프레임마다 올림.
struct alignas(16) LightningConstants
{
	DirectX::XMFLOAT3 color;   // 선형 RGB × intensity
	float curve;               // 이번 프레임 밝기 곡선 값 (첫 뇌격 정점 = 1)
	float reveal;              // 선도 진행도 (progress 가 이보다 큰 구간은 그리지 않음. 뇌격부터는 큰 값)
	float width;               // 띠 폭 (m)
	float coreWidth;           // 심 비율 (0..1)
	float minPixelWidth;       // 최소 화면 폭 (픽셀)
	float softDistance;        // 소프트 페이드 거리 (m). 0 = 끔
	float branchFade;          // 가지 밝기 배율 (뇌격 뒤 빨리 어두워짐)
	uint32_t pointCount;       // 점 수 (구간 = 점 수 − 1)
	float padding;
};

// t21 InstanceData — 인스턴싱 (Shaders/Mesh.hlsli 의 StructuredBuffer<InstanceData>, 오브젝트 셋).
// 프레임에 한 번 m_objects 전체를 올림.
// 행렬 관례는 b1 PerObject 와 같음 (world 는 전치, worldInvTranspose 칸에는 W⁻¹).
struct InstanceData
{
	DirectX::XMFLOAT4X4 world;
	DirectX::XMFLOAT4X4 worldInvTranspose;
	DirectX::XMFLOAT4X4 prevWorld;
};

// b4 Outline — 선택 외곽선 (Shaders/Outline.hlsli 의 cbuffer Outline, Layout_Outline).
// 찍기·외곽선 드로우 전에 한 번씩 올림.
struct alignas(16) OutlineConstants
{
	DirectX::XMFLOAT4 color;    // rgb = 선 색 (선형), a = 미사용
	DirectX::XMFLOAT4 params;   // x = 두께 (픽셀, 0 = 찍기), yz = 출력 크기 (픽셀), w = 미사용
};

// 후처리 패스 파라미터 (b4). 패스마다 올림 — 업로드 링을 쓰므로 프레임 안에서 여러 번 올려도 됨
// (b0 가 미리보기에서 그렇게 함). 톤 패스도 매 프레임 올리므로 효과가 전부 꺼져 있어도
// D3D12 의 "이번 프레임에 갱신되지 않은 Dynamic CB" 경고가 나지 않음.
struct alignas(16) PostParamsConstants
{
	// x = 모드 (PS_Post: 0 복사, 1 블러, 2 블룸 밝기 추출+축소, 3 축소, 4 확대, 5 깜빡임 값 표시),
	// y,z = 블러 방향 (텍셀 단위, 가로 (1,0) / 세로 (0,1)), w = 미사용
	DirectX::XMFLOAT4 pass;
	// 블러: x = 시그마(픽셀), y = 반경(픽셀, 정수로 읽음). 모션 블러: x = 셔터 배율, y = 최대 길이(픽셀), z = 샘플 수.
	// TAA: x = 고정·정지 α, y = 빠른 α 에 닿는 속도 (픽셀/프레임, 0 = 고정), z = 빠른 α, w = 깜빡임 감지 γmax (0 = 끔)
	DirectX::XMFLOAT4 blur;
	// x = 임계값, y = knee, z = 확대 결과에 곱할 배율 (축적 확대는 1, 마지막 합성은 intensity), w = 미사용
	// TAA: x = 재구성 필터 폭 (픽셀, 0 = 끔), y = 필터를 섞는 최소 비율
	DirectX::XMFLOAT4 bloom;
	// xy = 입력 텍스처 크기, zw = 출력 타깃 크기 (픽셀).
	// 톤 패스는 Load 좌표를 xy/zw 비로 늘려 읽음 (썸네일 = 축소 출력)
	DirectX::XMFLOAT4 view;
	// x = GreyScale 양 (0..1), y = 1 이면 색 효과를 건너뜀 (단계별 썸네일의 "효과 전" 그림), zw = 미사용
	DirectX::XMFLOAT4 grade;
};

struct alignas(16) PerObjectConstants
{
	DirectX::XMFLOAT4X4 world;
	DirectX::XMFLOAT4X4 worldInvTranspose;
	DirectX::XMFLOAT4X4 prevWorld;   // 지난 프레임 World (전치). 처음 보는 오브젝트·그림자 패스는 world 와 같음 (속도 0)
	// 오브젝트별 표면 강조 (Scene/Highlight.h). PS 가 읽음. 강조가 없는 오브젝트는 모두 0 — 화면이 예전과 같음.
	DirectX::XMFLOAT4 highlightTint;    // rgb = 섞을 색 (선형), a = 섞는 양 [0, 1]
	DirectX::XMFLOAT4 highlightFlash;   // rgb = 발광에 더할 색 (색 × 세기), a = 디졸브 경계 폭 (≥ 0. 남는 칸을 빌림 — 아래)
	DirectX::XMFLOAT4 highlightRim;     // rgb = 가장자리 빛 (색 × 세기), a = 지수 (≥ 0.1)
	// 디졸브 (Scene/Dissolve.h, Shaders/Dissolve.hlsli). PS 가 읽음.
	// 디졸브가 없는 오브젝트는 0 (경계 폭 highlightFlash.a 도 0).
	// 다섯 값(진행도·폭·경계 색 셋)을 float4 하나 + highlightFlash.a 에 넣어 전체를 256 B 로 맞춤:
	// D3D12 는 루트 CBV 크기를 256 단위로 올려 업로드 링에서 떼므로(D3D12Device::CreateBuffer),
	// 272 B 면 드로우마다 512 B 를 써서 한 프레임에 그릴 수 있는 드로우가 반으로 줆.
	DirectX::XMFLOAT4 dissolveEdge;     // rgb = 경계 빛 (색 × 세기), a = 진행도 [0, 1] (0 = 끔)
};

// b7 Skin — 스키닝 메시를 그릴 때만 올림. 앞의 n 개만 올려도 됨 (셰이더는 정점이 가리키는 조인트만 읽음).
struct alignas(16) SkinConstants
{
	DirectX::XMFLOAT4X4 joints[kMaxSkinJoints];   // 전치해서 저장
};
// b13 PrevSkin — 지난 프레임 팔레트. 같은 배치라 같은 구조체를 씀 (HLSL cbuffer PrevSkin).
// 스키닝 드로우가 속도를 쓸 때만 채움.
using PrevSkinConstants = SkinConstants;

// b9 Ocean — Gerstner 파도 (Shaders/Ocean.hlsli 의 cbuffer Ocean).
// 프레임에 한 번 올림 (바다가 없어도 파도 0 개로 — D3D12 Dynamic CB 는 프레임마다 한 번은 써야 함).
// 위상은 CPU 가 double 로 2π 에 감아서 넘김 (셰이더가 ω·t 를 곱하면 시간이 길어질수록 정밀도가 떨어짐).
struct alignas(16) OceanConstants
{
	DirectX::XMFLOAT4 waveA[kMaxOceanWaves];   // x = 방향 Dx, y = Dz (단위 벡터), z = 파수 k (2π / 파장), w = 진폭 A (m)
	DirectX::XMFLOAT4 waveB[kMaxOceanWaves];   // x = 경사 s (수평 모임, Σ s ≤ 1), y = 이번 위상 φ(t), z = 지난 위상 φ(t_prev), w = 0
	DirectX::XMFLOAT4 params;                  // x = 파도 수, y = fadeStart, z = fadeEnd (m, fadeEnd ≤ fadeStart 면 감쇠 없음), w = 0
	DirectX::XMFLOAT4 origin;                  // xz = 감쇠 기준점 (바다 오브젝트 월드 원점), yw = 0
};

// 조명 하나의 GPU 배치. HLSL(Shaders/Lighting.hlsli 의 LightData)과 메모리 배치가 바이트 단위로 같아야 함.
// 씬의 Light (Scene/Light.h) 를 Renderer 가 프레임마다 이것으로 옮겨 구조체 버퍼(t15)에 올림.
//
// HLSL 패킹 규칙 (cbuffer 와 같은 순서를 지키면 구조체 버퍼에서도 같음):
//   - 16바이트 레지스터 단위로 채우며, 벡터 하나가 레지스터 경계를 넘을 수 없음.
//   - 따라서 float3 다음에는 4바이트 스칼라를 두어 정확히 16바이트를 채움.
// 아래 필드 순서는 그 규칙에 맞춰 직접 배치한 것임. 필드를 하나 옮기면 HLSL 쪽도 같이 옮겨야 함.
struct GpuLight
{
	DirectX::XMFLOAT3 position;
	float intensity;

	DirectX::XMFLOAT3 direction;   // 정규화된 진행 방향
	float range;

	DirectX::XMFLOAT3 color;
	uint32_t type;   // LightType

	DirectX::XMFLOAT3 attenuation;
	float innerConeCos;

	float outerConeCos;
	uint32_t castShadows;
	int32_t shadowIndex;   // 이 조명의 첫 그림자 뷰 번호 (b6 의 views 인덱스). −1 = 그림자 없음. Renderer 가 프레임마다 정함
	float shadowFade;      // 그림자 농도 0..1 (Renderer::SelectLocalShadows. 방향광은 1)
};
static_assert(sizeof(GpuLight) == 80, "GpuLight 는 HLSL LightData 와 같이 80바이트(16바이트 레지스터 5개)여야 함");
static_assert(offsetof(GpuLight, castShadows) == 68, "castShadows 는 HLSL LightData 의 68바이트 위치여야 함");
static_assert(offsetof(GpuLight, shadowIndex) == 72, "shadowIndex 는 HLSL LightData 의 72바이트 위치여야 함");

// b2. 조명 배열은 여기 없음 — 구조체 버퍼(t15, StructuredBuffer<LightData>)에 있고 개수만 여기 둠.
struct alignas(16) LightConstants
{
	DirectX::XMFLOAT3 ambientColor;
	uint32_t lightCount;
	// t15 의 앞쪽 directionalCount 개가 방향광 (BuildGpuLights 가 방향광을 앞으로 모음).
	// 클러스터드 경로는 이것만 전부 돌고,
	// 나머지(지역광)는 클러스터 목록으로 찾음 — 방향광은 범위가 없어 모든 클러스터에 들어가기 때문.
	uint32_t directionalCount;
	uint32_t padding[3];
};

// b12: SSAO (Ssao.hlsli). 커널은 반구 안의 점 (탄젠트 공간, z = 노멀 쪽), 길이가 1 이하. 프레임에 한 번 올림.
struct alignas(16) SsaoConstants
{
	float radius;           // 월드 단위 반경 (m)
	float bias;             // 자기 가림 방지 (뷰 z 차이, m)
	float intensity;        // 가림 비율에 곱함
	float power;            // 최종 AO 에 거듭제곱 (대비)
	uint32_t sampleCount;   // 1 .. kMaxSsaoSamples
	uint32_t padding[3];
	DirectX::XMFLOAT4 kernel[kMaxSsaoSamples];   // xyz = 샘플 오프셋, w = 미사용
};

// b4 (SSR 추적·합성 셋): RendererSsr.cpp RenderSsr 가 뷰마다 한 번 올림. 길이는 월드 m.
struct alignas(16) SsrConstants
{
	DirectX::XMFLOAT4 trace;   // x = 걸음 수, y = 최대 거리, z = 두께, w = 거칠기 상한
	DirectX::XMFLOAT4 fade;    // x = 세기, y = 가장자리 페이드 (화면 몫), z = 거칠기 페이드 시작 (0.6 × 상한), w = 두께를 키우기 시작하는 뷰 거리 (m, 0 = 키우지 않음)
	DirectX::XMFLOAT4 jitter;  // x = 지터 씨앗 (프레임 번호, TAA·TSR 누적이 없으면 0), y = 지터 켬, z = 디버그 뷰 24, w = 비움
};

// b4 (TSR 준비·누적·깊이 셋): RendererTsr.cpp RunTsr 가 프레임마다 한 번 올림.
// 렌더 = 씬을 그린 크기, 출력 = 후처리·화면 크기.
struct alignas(16) TsrConstants
{
	DirectX::XMFLOAT4 size;       // xy = 렌더 크기, zw = 출력 크기 (픽셀)
	DirectX::XMFLOAT4 jitter;     // xy = 지터가 그림을 민 양 (렌더 픽셀, (jx, −jy) · 0.5 · 렌더 크기), z = 지터 위상 수, w = 히스토리 있음
	DirectX::XMFLOAT4 feedback;   // x = 정지 비중 (또는 고정 비중), y = 빠른 비중에 닿는 속도 (출력 픽셀/프레임, 0 = 고정), z = 빠른 비중, w = 깜빡임 감지 켬
	DirectX::XMFLOAT4 options;    // x = 잠금 켬, y = 깊이 거절 켬, z = 반응 마스크 배율 (0 = 끔·이번 프레임 효과 없음), w = 디버그 표시 (0 끔, 1 잠금, 2 깊이 거절, 3 반응, 4 깜빡임)
	DirectX::XMFLOAT4 extra;      // x = 노출, y = 재구성 필터 폭 (렌더 픽셀), z = 필터 최소 섞기 (배율 1 일 때), w = 깜빡임 상자 최대 배율 γmax (감지 끔 = 1)
};

// b4 (파동 시뮬레이션·기울기 셋): RendererRainWaves.cpp DispatchRainWaves 가 걸음마다 올림
// (shift·방식 sim.w·발 깊이만 걸음마다 다름).
// 격자 칸 (i, j) 의 가운데 = (grid.x + (i + 0.5) · grid.z, grid.y + (j + 0.5) · grid.z). 높이 단위는 m.
struct alignas(16) RainWaveConstants
{
	DirectX::XMFLOAT4 grid;    // x, y = 격자 최소 모서리 월드 x, z, z = 칸 크기 Δx (m), w = 해상도 (칸)
	DirectX::XMFLOAT4 sim;     // x = k = (c·Δt/Δx)², y = d = 0.25^(Δt/반감기), z = 발 개수,
	                           // w = 방식 (0 보통, 1 = h[n]·h[n−1] 을 0 으로 봄 (초기화 첫 걸음), 2 = 0 만 씀 (초기화 — 다음 걸음의 h[n−1]))
	int32_t shift[4];          // x, y = h[n] 을 밀어 읽을 칸, z, w = h[n−1] 을 밀어 읽을 칸 (새 칸 i 는 그 텍스처의 칸 i + shift).
	                           // 격자가 옮겨진 걸음은 h[n] 을, 그다음 걸음은 h[n−1] 을 그 이동만큼 밀어 읽음
	DirectX::XMFLOAT4 feet[kMaxRainWaveFeet];   // x, y = 발 월드 x, z, z = 가우스 반지름 (m), w = 이번 걸음에 깎는 깊이 (m)
};

// b4 (피사계 심도 셋 다섯): RendererDof.cpp PrepareDof 가 뷰마다 계산하고
// RenderDof 가 패스마다 올림 (mode.w 만 패스마다 다름).
// 길이는 m, 반경은 전체 해상도 픽셀.
// CoC 반경 r = 0.5 · A · f · (d − S) / (d · (S − f)) · lens.z (d = 뷰 공간 z, 앞 음수·뒤 양수, ±lens.w 로 자름).
struct alignas(16) DofConstants
{
	DirectX::XMFLOAT4 lens;    // x = 조리개 지름 A (m), y = 초점 거리 f (m), z = 화면 높이 / 센서 높이 (픽셀/m), w = 반경 상한 (픽셀)
	DirectX::XMFLOAT4 focus;   // x = 목표 초점 거리 (수동·오브젝트, m), y = 다가가는 비율 k (1 = 바로), zw = 화면 점 UV
	DirectX::XMFLOAT4 mode;    // x = 초점 방식 (0 수동, 1 화면 점, 2 오브젝트), y = 고리 수, z = 허용 CoC 반경 (픽셀, 디버그 뷰), w = 패스 모드 (타일: 0 줄이기, 1 넓히기)
	DirectX::XMFLOAT4 size;    // xy = 전체 해상도, zw = 반해상도
};

// b4 (SSS 셋): 피부 SSS 블러 (SssBlurPixelShader.hlsl). 커널은 RendererSss.cpp UploadSssConstants 가 만듦.
struct alignas(16) SssConstants
{
	DirectX::XMFLOAT4 kernel[kMaxSssSamples];   // rgb = 채널별 가중치 (채널마다 합 1), w = 오프셋 (mm). [0] = 가운데
	DirectX::XMFLOAT4 params;                   // xy = 방향, z = 0.001 × sssWidth (커널 mm → m), w = 표본 수
	DirectX::XMFLOAT4 params2;                  // x = 1 세로 (마지막) 패스, y = follow-surface 배율 (1/m)
};

// 재질: uvScale·unlit·normalStrength 를 포함함.
// PBR. specularColor·shininess 자리(16~31)에 emissive·metallic 이, 끝의 패딩 자리에
// roughness·occlusionStrength 가 들어감. 그 뒤로 확장 필드가 붙어 지금은 160B (아래 static_assert).
struct alignas(16) MaterialConstants
{
	DirectX::XMFLOAT4 baseColor;   // 정점 색·텍스처에 곱해짐
	DirectX::XMFLOAT3 emissive;    // 발광 계수 (선형)
	float metallic;
	DirectX::XMFLOAT2 uvScale;   // 타일링
	float unlit;                 // 1 = 조명 없이 알베도 출력
	float normalStrength;        // 노멀 맵 xy 배율. 0 = 노멀 맵 무시
	float alphaCutoff;           // 알파 컷아웃. 0 = 끔
	float roughness;
	float occlusionStrength;
	float ior;                         // KHR_materials_ior. 1.5 = F0 0.04
	DirectX::XMFLOAT3 specularColor;   // KHR_materials_specular. 비금속 F0 에 곱함
	float specularFactor;              // 비금속 반사 세기 = F90
	float clearcoatFactor;             // KHR_materials_clearcoat. 0 = 끔
	float clearcoatRoughness;
	float clearcoatNormalScale;
	float transmissionFactor;   // KHR_materials_transmission. 0 = 끔
	float blended;              // 1 = 블렌딩 패스로 그리는 재질 (알파 블렌드·투과). 출력을 미리 알파를 곱한 형태로 냄
	float dissolveNoiseScale;   // 디졸브 노이즈 UV 배율 (Material::dissolveNoiseScale). 예전 padding1 자리
	float shadingModel;         // ShadingModel (0 일반, 1 피부, 2 머리카락). 예전 padding2 자리
	float subsurfaceStrength;   // 피부 SSS 세기 배율. 예전 padding3 자리
	// 캐릭터 재질 (docs/features/character-materials/character-materials-plan.html 4.2). 112 → 144 바이트
	float detailUvScale;          // 디테일 노멀 UV 배율
	float detailNormalStrength;   // 0 = 디테일 노멀 무시
	float parallaxScale;          // 0 = 패럴랙스 끔
	float parallaxRefPlane;       // 오프셋 0 인 높이
	DirectX::XMFLOAT2 hairShift;   // 두 갈래 반사의 접선 기울임 (1차, 2차)
	float hairTransmission;        // 투과 세기 배율
	float hairDirectionMap;        // 1 = 가닥 방향 맵 있음, 0 = 탄젠트 프레임의 +V
	// 5단계 선택 과제 (docs/features/character-materials/character-materials-stage5-plan.html 4장). 144 → 160 바이트
	float skinTransmission;   // 피부 투과 세기. 0 = 끔 (3.2)
	float parallaxSteps;      // POM 최대 표본 수. 0 = 오프셋 한 번 (3.4)
	float hairModel;          // 0 = Kajiya-Kay, 1 = Marschner (3.5)
	float hairScatter;        // Marschner 다중 산란 배율 (3.5)
};

struct alignas(16) ShadowPassConstants
{
	DirectX::XMFLOAT4X4 shadowViewProj;   // 지금 그리는 그림자 뷰 (전치해서 올림)
};

struct alignas(16) ShadowViewData
{
	DirectX::XMFLOAT4X4 viewProj;   // 월드 → 이 뷰의 클립 (전치해서 올림)
	DirectX::XMFLOAT4 atlasRect;    // xy = 아틀라스 UV 시작, zw = UV 크기
	DirectX::XMFLOAT4 params;       // x = NDC 깊이 바이어스, y = 텍셀의 월드 크기(직교) / 그 계수(원근, × 거리),
									// z = 1 원근 · 0 직교, w = 0 이면 t8 의 메인 아틀라스 · 1 이면 t14 의 CSM 아틀라스
	DirectX::XMFLOAT4 depthRange;   // x = near, y = far (m). 그림자 맵 깊이 → 빛 방향 거리 (피부 투과, stage5-plan 3.2). zw 미사용
};

struct alignas(16) ShadowConstants
{
	ShadowViewData views[MAX_SHADOW_VIEWS];
	DirectX::XMFLOAT4 cascadeSplits;    // 단계 7. 캐스케이드 i 가 끝나는 카메라 전방 거리. CSM 이 꺼져 있으면 x = 카메라를 따라가는 단일 뷰의 가장자리 페이드 폭 (0 = 끔)
	DirectX::XMFLOAT4 cascadeOrigin;    // xyz = 캐스케이드를 계산한 카메라 위치, w = 캐스케이드 수 (0 = CSM 끔)
	DirectX::XMFLOAT4 cascadeForward;   // xyz = 그 카메라의 전방, w = 캐스케이드 경계 블렌딩 비율 (0 = 끔)
	DirectX::XMFLOAT4 atlasParams;      // x = 1/아틀라스 크기, y = PCF 여백(텍셀), z = 지역광 노멀 오프셋(텍셀, 단계 5), w = 미사용
	DirectX::XMFLOAT4 csmAtlasParams;   // xy = 1/CSM 아틀라스 (가로, 세로), zw = 미사용
};

// C++20: consteval 검사 함수.
// cbuffer 는 16바이트 레지스터 단위로 올라가고 D3D11 은 65,536바이트가 상한임.
// consteval 이라 런타임에는 존재하지 않는 함수임 — static_assert 안에서만 호출됨.
// 아래의 정확한 크기 단언은 그대로 둠 (HLSL 과 바이트 단위로 대조하는 것이 실제 검사).
// 이 함수는 새 cbuffer 를 추가할 때 먼저 걸리는 일반 규칙임.
consteval bool IsValidConstantBufferSize(size_t bytes)
{
	return bytes > 0 && bytes % 16 == 0 && bytes <= 65536;
}
// b8: 파티클 이미터 하나 (Particle.hlsli 의 cbuffer ParticleEmitter 와 같은 순서).
// 이미터마다 Dynamic 버퍼 한 벌이고 프레임에 한 번 올림 —
// 시뮬레이션(CS)과 뷰마다의 그리기(VS/PS)가 같은 값을 읽음.
// 공용 버퍼 하나를 단계 사이에 다시 올리면 D3D12 루트 CBV 주소가 바뀌는 순서 문제가 생기므로
// 단계별로 나눠 올리지 않음.
struct alignas(16) ParticleEmitterConstants
{
	DirectX::XMFLOAT3 position;    // 이미터 월드 위치 (오브젝트 월드 행렬의 원점). Emit: 생성 위치의 중심
	float deltaTime;               // 이번 프레임 시뮬레이션 시간 (초). --particle-step 이면 고정, 아니면 경과 시간을 [0, 0.1] 로 자름
	DirectX::XMFLOAT3 direction;   // 방출 방향 (오브젝트 로컬 +Y 의 월드 방향, 정규화). Emit: 원뿔의 축
	float spreadCos;               // cos(spreadAngle). 1 = 한 방향, −1 = 모든 방향
	DirectX::XMFLOAT3 color;       // 선형 RGB × intensity (HDR). VS 의 정점 색
	float lifetime;                // 수명 (초, ≥ 0.01). 태어날 때 파티클에 복사
	DirectX::XMFLOAT3 gravity;     // 가속도 (m/s², 월드). Emit·Sim
	float emitRadius;              // 생성 위치가 퍼지는 구의 반지름 (m)
	float startSpeed;              // 방출 속력 (m/s)
	float speedVariation;          // 0..1. 속력 = startSpeed × (1 − variation × 난수)
	float startSize;               // 태어날 때 쿼드 한 변 (m)
	float endSize;                 // 수명 끝의 쿼드 한 변 (m). 수명 진행률로 보간
	uint32_t capacity;             // 파티클 버퍼 칸 수 (maxParticles 를 [1, 262144] 로 자름). Reset 범위, 정렬 길이 계산
	uint32_t spawnCount;           // 이번 프레임에 태어나길 원하는 수 (0 ≤ spawnCount ≤ capacity). 사망 목록이 모자라면 GPU 가 줄임
	uint32_t seed;                 // 난수 씨앗 (이미터의 프레임 번호). 같은 씨앗·같은 dt 면 같은 파티클이 태어남
	uint32_t collide;              // 1 이면 깊이 버퍼 충돌
	float softDistance;            // 소프트 파티클 거리 (m). 0 = 끔
	float bounce;                  // 충돌 반발 계수 0..1 (0 미끄러짐, 1 완전 탄성)
	float opacity;                 // 알파 모드의 불투명도 배율 0..1 (PS)
	uint32_t blendMode;            // 0 가산 (PS 가 알파 0), 1 알파 (프리멀티플라이드, 정렬)
	DirectX::XMFLOAT3 endTint;     // 수명 끝의 색 배율 (1 → endTint 선형 보간)
	float padding;                 // 16바이트 칸 맞춤
	DirectX::XMFLOAT3 wind;        // 바람 = 속도가 끌려가는 목표 (m/s, 월드). Sim
	float drag;                    // 끌려가는 세기 (1/초, ≥ 0). 0 = 끔. Sim
};

// b9: 파티클 충돌 (메인 뷰의 깊이로 화면 공간 충돌). 행렬은 전치해서 올림 (PerFrame 과 같음).
struct alignas(16) ParticleCollisionConstants
{
	DirectX::XMFLOAT4X4 viewProj;
	DirectX::XMFLOAT4X4 invViewProj;
	float depthA;        // 투영 행렬 _33 (행 벡터 기준 [2][2]). 깊이 → 뷰 z 복원
	float depthB;        // _43 ([3][2])
	float perspective;   // 1 원근, 0 직교
	float thickness;     // 표면 뒤 이 거리(m) 안에 들어온 파티클만 충돌로 봄 (얇은 물체 뒤로 지나가는 것은 통과)
	uint32_t width;      // 깊이 텍스처 크기
	uint32_t height;
	uint32_t padding[2];
};

// b10: 정렬 키를 만들 뷰의 view 행렬 (전치). 뷰마다 Dynamic 버퍼 하나.
struct alignas(16) ParticleSortViewConstants
{
	DirectX::XMFLOAT4X4 view;
};

// b11: 바이토닉 정렬 한 단계. 단계마다 Default 상수 버퍼를 초기 데이터로 한 번 만듦 —
// 디스패치마다 다른 값을 Dynamic 버퍼 하나에 다시 올릴 수 없음 (D3D12 의 프레임당 한 번 규칙).
// 크기를 256 으로 맞춤: D3D12 백엔드가 상수 버퍼 크기를 256 의 배수로 올리고 그 크기만큼 초기 데이터를 복사함.
struct alignas(16) ParticleSortStepConstants
{
	uint32_t k;
	uint32_t j;
	uint32_t padding[62];
};

// b13: GPU 클러스터 비닝 한 뷰의 값. 뷰마다 Dynamic 버퍼 한 벌 (메인, 미리보기) —
// 같은 Dynamic 버퍼를 한 프레임에 두 번 올리지 않음.
// 슬라이스 경계 z 는 CPU 비닝과 같은 값 (std::pow) 을 그대로 올려 상자의 앞·뒤 면이 두 경로에서 같게 함.
struct alignas(16) ClusterBinConstants
{
	DirectX::XMFLOAT4 viewColumn[3];   // 월드 → 뷰: x = dot(float4(p, 1), viewColumn[0]) … (행 벡터 view 의 열 0..2)
	DirectX::XMFLOAT4 projScale;       // (P._11, P._22, P._31, P._32) — 행 벡터 투영의 x·y 배율과 원근의 z 항
	DirectX::XMFLOAT4 projOffset;      // (P._41, P._42, near, far) — 직교의 이동 항, 깊이 범위
	DirectX::XMFLOAT4 sliceZ[7];       // 슬라이스 경계 z_0 .. z_24 (25 개를 float4 7 칸에 채움)
	uint32_t lightCount;               // t7·t15 의 유효 원소 수
	uint32_t tileStride;               // u2 에서 타일 하나의 워드 수 (= ⌈조명 버퍼 용량 / 32⌉)
	uint32_t perspective;              // 1 원근, 0 직교
	uint32_t maxRefs;                  // u4 용량 (kMaxClusterLightRefs). 넘치는 쌍은 버리고 통계에 남김
	uint32_t useTiles;                 // 1 = 2단계 (상자가 자기 타일 마스크의 조명만 봄), 0 = 1단계 (상자마다 조명 전체 — 비교 측정용)
	uint32_t padding[3];
};

static_assert(IsValidConstantBufferSize(sizeof(PerFrameConstants)), "PerFrameConstants 는 16의 배수여야 함");
static_assert(sizeof(ParticleEmitterConstants) == 144, "ParticleEmitterConstants: 16 * 9");
static_assert(offsetof(ParticleEmitterConstants, wind) == 128, "ParticleEmitterConstants.wind");
static_assert(offsetof(ParticleEmitterConstants, softDistance) == 96, "ParticleEmitterConstants.softDistance");
static_assert(sizeof(ParticleCollisionConstants) == 160, "ParticleCollisionConstants: 64 * 2 + 16 * 2");
static_assert(sizeof(ParticleSortViewConstants) == 64, "ParticleSortViewConstants");
static_assert(sizeof(ClusterBinConstants) == 224, "ClusterBinConstants: 16 * 14");
static_assert(offsetof(ClusterBinConstants, sliceZ) == 80, "ClusterBinConstants.sliceZ");
static_assert(offsetof(ClusterBinConstants, lightCount) == 192, "ClusterBinConstants.lightCount");
static_assert(sizeof(ParticleSortStepConstants) == 256, "ParticleSortStepConstants: D3D12 가 CB 를 256 으로 올리므로 초기 데이터도 256");
static_assert(offsetof(ParticleEmitterConstants, startSpeed) == 64, "ParticleEmitterConstants.startSpeed");
static_assert(offsetof(ParticleEmitterConstants, capacity) == 80, "ParticleEmitterConstants.capacity");
static_assert(offsetof(ParticleEmitterConstants, seed) == 88, "ParticleEmitterConstants.seed");
static_assert(IsValidConstantBufferSize(sizeof(PerObjectConstants)), "PerObjectConstants 는 16의 배수여야 함");
static_assert(IsValidConstantBufferSize(sizeof(LightConstants)), "LightConstants 는 16의 배수여야 함");
static_assert(IsValidConstantBufferSize(sizeof(MaterialConstants)), "MaterialConstants 는 16의 배수여야 함");
static_assert(IsValidConstantBufferSize(sizeof(PostParamsConstants)), "PostParamsConstants 는 16의 배수여야 함");
static_assert(IsValidConstantBufferSize(sizeof(ShadowPassConstants)), "ShadowPassConstants 는 16의 배수여야 함");
static_assert(IsValidConstantBufferSize(sizeof(ShadowConstants)), "ShadowConstants 는 16의 배수여야 함");
static_assert(sizeof(PostParamsConstants) == 80, "PostParamsConstants: 16 * 5");

// 항목별 크기는 단언 메시지에 적음.
static_assert(sizeof(PerFrameConstants) == 1136, "PerFrameConstants: 64*3 + 16 * 7 + 64 + 16 * 4 + 64 * 2 + 16 + 16 * 7 (비·파동·지붕 밑) + 16 + 16 * 24 (반사 프로브) + 16 * 3 (안개)");
static_assert(offsetof(PerFrameConstants, rainParams) == 576, "PerFrameConstants.rainParams");
static_assert(offsetof(PerFrameConstants, rainSurface) == 624, "PerFrameConstants.rainSurface");
static_assert(offsetof(PerFrameConstants, rainRipple) == 640, "PerFrameConstants.rainRipple");
static_assert(offsetof(PerFrameConstants, rainWave) == 656, "PerFrameConstants.rainWave");
static_assert(offsetof(PerFrameConstants, rainShelter) == 672, "PerFrameConstants.rainShelter");
static_assert(offsetof(PerFrameConstants, probeParams) == 688, "PerFrameConstants.probeParams");
static_assert(offsetof(PerFrameConstants, probeData) == 704, "PerFrameConstants.probeData");
static_assert(offsetof(PerFrameConstants, fogColor) == 1088, "PerFrameConstants.fogColor");
static_assert(sizeof(ProbeConstants) == 32, "ProbeConstants: 16 * 2");
static_assert(sizeof(RainConstants) == 144, "RainConstants: 16 * 9");
static_assert(offsetof(RainConstants, splashDropsMin) == 128, "RainConstants.splashDropsMin");
static_assert(sizeof(OutlineConstants) == 32, "OutlineConstants: 16 * 2");
static_assert(sizeof(TrailSection) == 32, "TrailSection: 16 * 2 (구조체 버퍼 stride)");
static_assert(sizeof(TrailConstants) == 64, "TrailConstants: 16 * 4");
static_assert(sizeof(LightningPoint) == 32, "LightningPoint: 16 * 2 (구조체 버퍼 stride)");
static_assert(sizeof(LightningConstants) == 48, "LightningConstants: 16 * 3");
static_assert(sizeof(InstanceData) == 192, "InstanceData: 64 * 3 (구조체 버퍼 stride)");
static_assert(offsetof(RainConstants, nearFade) == 64, "RainConstants.nearFade");
static_assert(offsetof(RainConstants, splashGrid) == 80, "RainConstants.splashGrid");
static_assert(offsetof(RainConstants, splashNearGrid) == 96, "RainConstants.splashNearGrid");
static_assert(offsetof(RainConstants, splashSpeed) == 112, "RainConstants.splashSpeed");
static_assert(offsetof(PerFrameConstants, unjitteredViewProj) == 432, "PerFrameConstants.unjitteredViewProj");
static_assert(offsetof(PerFrameConstants, prevUnjitteredViewProj) == 496, "PerFrameConstants.prevUnjitteredViewProj");
static_assert(offsetof(PerFrameConstants, temporalParams) == 560, "PerFrameConstants.temporalParams");
static_assert(offsetof(PerFrameConstants, invViewProj) == 304, "PerFrameConstants.invViewProj");
static_assert(offsetof(PerFrameConstants, screenParams) == 368, "PerFrameConstants.screenParams");
static_assert(offsetof(PerFrameConstants, clusterParams) == 384, "PerFrameConstants.clusterParams");
static_assert(offsetof(PerFrameConstants, clusterDepth) == 400, "PerFrameConstants.clusterDepth");
static_assert(offsetof(PerFrameConstants, aoParams) == 416, "PerFrameConstants.aoParams");
static_assert(sizeof(SsaoConstants) == 544, "SsaoConstants: 16 * 2 + 16 * 32");
static_assert(offsetof(SsaoConstants, kernel) == 32, "SsaoConstants.kernel");
static_assert(sizeof(DofConstants) == 64, "DofConstants: float4 네 칸");
static_assert(sizeof(SsrConstants) == 48, "SsrConstants: float4 세 칸");
static_assert(sizeof(TsrConstants) == 80, "TsrConstants: float4 다섯 칸");
static_assert(sizeof(RainWaveConstants) == 48 + 16 * kMaxRainWaveFeet, "RainWaveConstants: 머리 48 B + 발 32 × 16 B = 560 B");
static_assert(sizeof(SssConstants) == 16 * (kMaxSssSamples + 2), "SssConstants: 커널 25 + 파라미터 2");
static_assert(offsetof(SssConstants, params) == 16 * kMaxSssSamples, "SssConstants.params");
static_assert(offsetof(PerFrameConstants, cameraPosition) == 192, "PerFrameConstants.cameraPosition");
static_assert(offsetof(PerFrameConstants, time) == 204, "PerFrameConstants.time");
static_assert(offsetof(PerFrameConstants, shadowParams) == 208, "PerFrameConstants.shadowParams");
static_assert(offsetof(PerFrameConstants, debugParams) == 224, "PerFrameConstants.debugParams");
static_assert(offsetof(PerFrameConstants, environmentParams) == 240, "PerFrameConstants.environmentParams");
static_assert(offsetof(PerFrameConstants, outputParams) == 256, "PerFrameConstants.outputParams");
static_assert(offsetof(PerFrameConstants, shadowExtra) == 272, "PerFrameConstants.shadowExtra");
static_assert(offsetof(PerFrameConstants, iblTint) == 288, "PerFrameConstants.iblTint");

static_assert(sizeof(OceanConstants) == 288, "OceanConstants: 16 * 8 * 2 + 16 * 2");
static_assert(offsetof(OceanConstants, waveB) == 128, "OceanConstants.waveB");
static_assert(offsetof(OceanConstants, params) == 256, "OceanConstants.params");
static_assert(offsetof(OceanConstants, origin) == 272, "OceanConstants.origin");

static_assert(sizeof(PerObjectConstants) == 256, "PerObjectConstants: 64*3 + 16*4 (256 을 넘으면 D3D12 업로드 링 조각이 512 B 가 됨)");
static_assert(offsetof(PerObjectConstants, prevWorld) == 128, "PerObjectConstants.prevWorld");
static_assert(offsetof(PerObjectConstants, highlightTint) == 192, "PerObjectConstants.highlightTint");
static_assert(offsetof(PerObjectConstants, highlightFlash) == 208, "PerObjectConstants.highlightFlash");
static_assert(offsetof(PerObjectConstants, highlightRim) == 224, "PerObjectConstants.highlightRim");
static_assert(offsetof(PerObjectConstants, dissolveEdge) == 240, "PerObjectConstants.dissolveEdge");
static_assert(IsValidConstantBufferSize(sizeof(SkinConstants)), "SkinConstants 는 16의 배수여야 함");
static_assert(sizeof(SkinConstants) == 64 * kMaxSkinJoints, "SkinConstants: 64 * 조인트 수 (HLSL cbuffer Skin)");
static_assert(offsetof(PerObjectConstants, worldInvTranspose) == 64, "PerObjectConstants.worldInvTranspose");

static_assert(sizeof(LightConstants) == 32, "LightConstants: 16 * 2");
static_assert(offsetof(LightConstants, lightCount) == 12, "LightConstants.lightCount");
static_assert(offsetof(LightConstants, directionalCount) == 16, "LightConstants.directionalCount");

static_assert(sizeof(MaterialConstants) == 160, "MaterialConstants: 16 * 10");
static_assert(offsetof(MaterialConstants, emissive) == 16, "MaterialConstants.emissive");
static_assert(offsetof(MaterialConstants, metallic) == 28, "MaterialConstants.metallic");
static_assert(offsetof(MaterialConstants, uvScale) == 32, "MaterialConstants.uvScale");
static_assert(offsetof(MaterialConstants, unlit) == 40, "MaterialConstants.unlit");
static_assert(offsetof(MaterialConstants, normalStrength) == 44, "MaterialConstants.normalStrength");
static_assert(offsetof(MaterialConstants, alphaCutoff) == 48, "MaterialConstants.alphaCutoff");
static_assert(offsetof(MaterialConstants, roughness) == 52, "MaterialConstants.roughness");
static_assert(offsetof(MaterialConstants, occlusionStrength) == 56, "MaterialConstants.occlusionStrength");
static_assert(offsetof(MaterialConstants, ior) == 60, "MaterialConstants.ior");
static_assert(offsetof(MaterialConstants, specularColor) == 64, "MaterialConstants.specularColor");
static_assert(offsetof(MaterialConstants, specularFactor) == 76, "MaterialConstants.specularFactor");
static_assert(offsetof(MaterialConstants, clearcoatFactor) == 80, "MaterialConstants.clearcoatFactor");
static_assert(offsetof(MaterialConstants, transmissionFactor) == 92, "MaterialConstants.transmissionFactor");
static_assert(offsetof(MaterialConstants, blended) == 96, "MaterialConstants.blended");
static_assert(offsetof(MaterialConstants, dissolveNoiseScale) == 100, "MaterialConstants.dissolveNoiseScale");
static_assert(offsetof(MaterialConstants, shadingModel) == 104, "MaterialConstants.shadingModel");
static_assert(offsetof(MaterialConstants, detailUvScale) == 112, "MaterialConstants.detailUvScale");
static_assert(offsetof(MaterialConstants, hairShift) == 128, "MaterialConstants.hairShift");
static_assert(offsetof(MaterialConstants, skinTransmission) == 144, "MaterialConstants.skinTransmission");

static_assert(sizeof(ShadowPassConstants) == 64, "ShadowPassConstants: 64");

static_assert(sizeof(ShadowViewData) == 112, "ShadowViewData: 64 + 16 + 16 + 16");
static_assert(offsetof(ShadowViewData, atlasRect) == 64, "ShadowViewData.atlasRect");
static_assert(offsetof(ShadowViewData, params) == 80, "ShadowViewData.params");
static_assert(offsetof(ShadowViewData, depthRange) == 96, "ShadowViewData.depthRange");

static_assert(sizeof(ShadowConstants) == 7696, "ShadowConstants: 112*68 + 16*5");
static_assert(offsetof(ShadowConstants, cascadeSplits) == 7616, "ShadowConstants.cascadeSplits");
static_assert(offsetof(ShadowConstants, cascadeOrigin) == 7632, "ShadowConstants.cascadeOrigin");
static_assert(offsetof(ShadowConstants, cascadeForward) == 7648, "ShadowConstants.cascadeForward");
static_assert(offsetof(ShadowConstants, atlasParams) == 7664, "ShadowConstants.atlasParams");
static_assert(offsetof(ShadowConstants, csmAtlasParams) == 7680, "ShadowConstants.csmAtlasParams");

// GPU 컬링 (b0, t0, t1 — Layout_InstanceCull).
// 평면은 CPU Frustum 의 값을 그대로 (같은 식으로 검사해 CPU 컬링과 결과를 맞춤).
struct alignas(16) InstanceCullConstants
{
	DirectX::XMFLOAT4 planes[6];   // xyz = 안쪽을 향한 단위 법선, w = d (Frustum::planes)
	uint32_t planeCount;           // Frustum::count (퇴화한 평면은 빠짐)
	uint32_t candidateCount;
	uint32_t batchCount;
	uint32_t pad;
};
static_assert(sizeof(InstanceCullConstants) == 112, "InstanceCullConstants: 16*6 + 16");

// 후보 하나 = 배치에 든 항목 하나.
// 구는 ObjectData::sphere (월드), object 는 m_objects 번호 (t21·스트림 값), batch 는 배치 번호.
struct CullCandidate
{
	DirectX::XMFLOAT4 sphere;
	uint32_t object;
	uint32_t batch;
	uint32_t pad[2];
};
static_assert(sizeof(CullCandidate) == 32, "CullCandidate: 32");

// 배치 하나. 리셋 CS 가 인자 {indexCount, 0, startIndex, baseVertex, streamBase} 로 씀.
// streamBase = 스트림에서 이 배치 구간의 시작 (= DrawIndexedInstanced 의 StartInstanceLocation).
// 구간 크기는 배치의 항목 수 (CPU 가 앎).
struct CullBatch
{
	uint32_t indexCount;
	uint32_t startIndex;
	int32_t baseVertex;
	uint32_t streamBase;
};
static_assert(sizeof(CullBatch) == 16, "CullBatch: 16");

// 가림 컬링 (b0, t0 — Layout_OcclusionCull, Shaders/Occlusion.hlsli). 행렬은 전치해서 올림.
struct alignas(16) OcclusionCullConstants
{
	DirectX::XMFLOAT4X4 viewProj;       // 이번 프레임, 지터 없음
	DirectX::XMFLOAT4X4 prevViewProj;   // 피라미드를 만든 프레임
	uint32_t batchCount;
	uint32_t candidateCount;
	uint32_t prevValid;
	uint32_t pad;
	uint32_t viewSize[2];
	uint32_t groups[2];   // 64 픽셀 칸 수
};
static_assert(sizeof(OcclusionCullConstants) == 160, "OcclusionCullConstants: 64*2 + 32");

struct OcclusionCandidate
{
	DirectX::XMFLOAT3 center;   // 월드 축 정렬 상자
	uint32_t object;
	DirectX::XMFLOAT3 extent;
	uint32_t batch;
};
static_assert(sizeof(OcclusionCandidate) == 32, "OcclusionCandidate: 32");

// UI 캔버스 행렬 (b4, UI 셋). 캔버스 좌표 → 클립. 메인·미리보기 두 뷰의 캔버스를 한 배열에 (전치해서 올림)
struct alignas(16) UIConstants
{
	DirectX::XMFLOAT4X4 canvasMatrices[kMaxUICanvases];
};
static_assert(sizeof(UIConstants) == 64 * kMaxUICanvases, "UIConstants: 64 * 32");
