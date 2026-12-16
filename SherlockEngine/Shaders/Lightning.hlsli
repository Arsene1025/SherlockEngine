// 낙뢰 (docs/features/lightning/lightning-plan.html).
// 번개 셋 (Layout_Trail 과 같은 모양) 의 b8 상수와 t21 점 배열, 깊이 셋의 t23, VS → PS 구조체.
// 상수버퍼와 구조체 배치는 Graphics/ShaderConstants.h 의 LightningConstants·LightningPoint 와 바이트 단위로 같아야 함.
#ifndef SHERLOCK_LIGHTNING_HLSLI
#define SHERLOCK_LIGHTNING_HLSLI

#include "Common.hlsli"

// b8: 번개 하나 (48 바이트). CPU 가 그리는 프레임마다 올림 (Renderer::UpdateLightning).
cbuffer Lightning : register(b8)
{
    float3 lightningColor;        // 선형 RGB × intensity
    float lightningCurve;         // 이번 프레임 밝기 곡선 값
    float lightningReveal;        // 선도 진행도 — progress 가 이보다 큰 구간은 접음
    float lightningWidth;         // 띠 폭 (m)
    float lightningCoreWidth;     // 심 비율 (0..1)
    float lightningMinPixelWidth; // 최소 화면 폭 (픽셀)
    float lightningSoftDistance;  // 소프트 페이드 거리 (m). 0 = 끔
    float lightningBranchFade;    // 가지 밝기 배율
    uint lightningPointCount;     // 점 수
    float lightningPadding;
}

// 점 하나 (32 바이트). brightness < 0 이면 새 줄의 첫 점 (실제 밝기 = −brightness − 1) — 앞 점과 잇지 않음.
struct LightningPoint
{
    float3 position;   // 월드
    float brightness;
    float progress;    // 선도 진행도
    float isBranch;    // 1 = 가지
    float2 padding;
};

StructuredBuffer<LightningPoint> lightningPoints : register(t21);

// t23: 이 뷰의 깊이 (DepthRead). 후처리 단계에서 그리므로 깊이 테스트 대신 직접 비교함.
Texture2D<float> lightningSceneDepth : register(t23);

struct LightningVSOutput
{
    float4 position : SV_POSITION;
    float u : TEXCOORD0;            // 띠 가로 좌표 −1..1 (0 = 가운데 심)
    float brightness : TEXCOORD1;   // 점 밝기 × 최소 폭 보정 × 가지 배율
    float viewZ : TEXCOORD2;        // 뷰 공간 z (깊이 비교)
};

#endif // SHERLOCK_LIGHTNING_HLSLI
