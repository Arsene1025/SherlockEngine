// 피사계 심도 공용 선언 (docs/features/dof/dof-plan.html, Graphics/RendererDof.cpp). 컴퓨트 다섯 패스가 include 함:
//   DofFocusComputeShader      초점 거리 (화면 점 중앙값) + 지수 감쇠 → 초점 버퍼 (u2)
//   DofPrepareComputeShader    hdr·깊이 → 반해상도 색 + 부호 있는 CoC 반경
//   DofTileComputeShader       16 px 타일의 앞·뒤 최대 반경 (모드 0 줄이기, 1 이웃 타일까지 넓히기)
//   DofGatherComputeShader     앞·뒤 필드 모으기 (scatter-as-gather: 표본의 CoC 가 이 픽셀까지 닿을 때만 받음)
//   DofCompositeComputeShader  전체 해상도 합성 → post.temp (디버그 뷰 23 이면 CoC 색)
// 셋은 패스마다 따로 (Layout_DofFocus·Prepare·Tile·Gather·Composite) — 각 셰이더 파일이 자기 슬롯만 선언함.
// Post.hlsli 를 include 하지 않음 (b4 PostParams 와 같은 번호라 겹침). 전부 Load 로 읽어 샘플러가 없음.
#ifndef SHERLOCK_DOF_HLSLI
#define SHERLOCK_DOF_HLSLI

#include "Common.hlsli"

// b4: Graphics/ShaderConstants.h DofConstants 와 바이트 단위로 같음. 길이는 m, 반경은 전체 해상도 픽셀.
cbuffer DofConstants : register(b4)
{
    float4 dofLens;    // x = 조리개 지름 A, y = 초점 거리 f, z = 화면 높이 / 센서 높이 (픽셀/m), w = 반경 상한 (픽셀)
    float4 dofFocus;   // x = 목표 초점 거리 (수동·오브젝트), y = 다가가는 비율 k (1 = 바로), zw = 화면 점 UV
    float4 dofMode;    // x = 초점 방식 (0 수동, 1 화면 점, 2 오브젝트), y = 고리 수, z = 허용 CoC 반경 (픽셀), w = 패스 모드
    float4 dofSize;    // xy = 전체 해상도, zw = 반해상도
};

static const float kDofTileSize = 16.0f;   // 타일 한 변 (전체 해상도 픽셀) = 반해상도 8 픽셀

// 장치 깊이 (D24, 표준 Z) → 뷰 공간 z. b0 clusterParams: z = near, w = far.
// DOF 는 원근 카메라만 도므로 원근 식만 씀
// (Temporal.hlsli 의 LinearViewDepth 와 같은 식 — 그 헤더는 Post.hlsli 를 끌어와 여기서 쓰지 않음).
float DofViewDepth(float deviceDepth)
{
    const float n = clusterParams.z;
    const float f = clusterParams.w;
    return n * f / (f - deviceDepth * (f - n));
}

// 얇은 렌즈 CoC 반경 (전체 해상도 픽셀). 센서 위 지름 = A · f · |d − S| / (d · (S − f)),
// 픽셀 = 지름 / 센서 높이 × 화면 높이, 반경 = 절반.
// 부호: 초점보다 가까우면 음수 (앞 필드), 멀면 양수 (뒤 필드). 상한 ±dofLens.w 로 자름.
float DofCocRadius(float viewDepth, float focusDistance)
{
    const float d = max(viewDepth, 1.0e-4f);
    const float r = 0.5f * dofLens.x * dofLens.y * (d - focusDistance) / (d * (focusDistance - dofLens.y)) * dofLens.z;
    return clamp(r, -dofLens.w, dofLens.w);
}

float DofLuma(float3 color)
{
    return dot(color, float3(0.2126f, 0.7152f, 0.0722f));
}

int2 DofTileCount()
{
    return int2(ceil(dofSize.xy / kDofTileSize));
}

#endif
