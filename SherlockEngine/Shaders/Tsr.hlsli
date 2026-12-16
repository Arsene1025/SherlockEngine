// TSR 식 시간 누적·업스케일 (docs/features/tsr/tsr-plan.html, Graphics/RendererTsr.cpp).
// 준비·누적 컴퓨트와 깊이 PS 가 같이 쓰는 선언.
//   b0 PerFrame (Common.hlsli: 이번 프레임 메인 카메라, 렌더 크기), b4 TsrConstants
//   t13 hdr · t23 깊이 · t7 속도 (모두 렌더 크기)
// 상수버퍼 배치는 Graphics/ShaderConstants.h 의 TsrConstants 와 바이트 단위로 같아야 함.
//
// 좌표: 렌더 픽셀 i 의 표본은 지터 없는 렌더 화면에서 (i + 0.5) − tsrJitter.xy 자리에 있음
// (지터가 그림을 tsrJitter.xy 만큼 밂).
// 출력 픽셀 o 의 가운데는 uv = (o + 0.5) / 출력 크기, 지터 없는 렌더 좌표로 u = uv · 렌더 크기.
#ifndef SHERLOCK_TSR_HLSLI
#define SHERLOCK_TSR_HLSLI

#include "Common.hlsli"

cbuffer TsrConstants : register(b4)
{
    float4 tsrSize;       // xy = 렌더 크기, zw = 출력 크기
    float4 tsrJitter;     // xy = 지터 밀림 (렌더 픽셀), z = 위상 수, w = 히스토리 있음
    float4 tsrFeedback;   // x = 정지 비중, y = 빠른 비중 속도 (출력 픽셀/프레임, 0 = 고정), z = 빠른 비중, w = 깜빡임 감지
    float4 tsrOptions;    // x = 잠금, y = 깊이 거절, z = 반응 마스크 배율 (0 = 없음), w = 디버그 표시
    float4 tsrExtra;      // x = 노출, y = 재구성 필터 폭 (렌더 픽셀), z = 필터 최소 섞기, w = 깜빡임 상자 최대 배율 γmax
}

Texture2D<float4> tsrColor : register(t13);
Texture2D<float> tsrDepth : register(t23);
Texture2D<float2> tsrVelocity : register(t7);

int2 TsrRenderMax()
{
    return int2(tsrSize.xy) - 1;
}

// 장치 깊이 → 카메라 앞 거리
// (Temporal.hlsli 의 LinearViewDepth 와 같은 식. 그 헤더는 b4 PostParams 를 선언해 같이 쓸 수 없음)
float TsrViewDepth(float deviceDepth)
{
    const float n = clusterParams.z;
    const float f = clusterParams.w;
    return clusterParams.y > 0.5f ? n * f / (f - deviceDepth * (f - n)) : n + deviceDepth * (f - n);
}

float3 TsrRgbToYCoCg(float3 c)
{
    return float3(dot(c, float3(0.25f, 0.5f, 0.25f)), dot(c, float3(0.5f, 0.0f, -0.5f)), dot(c, float3(-0.25f, 0.5f, -0.25f)));
}

float3 TsrYCoCgToRgb(float3 c)
{
    const float t = c.x - c.z;
    return float3(t + c.y, c.x + c.z, t - c.y);
}

// FSR2 (ffx_fsr2_common.h) 와 같은 식: 큰 채널로 나누는 톤매핑 (색이 덜 바램), 지각 밝기 L* (0~100)
float3 TsrTonemap(float3 rgb)
{
    return rgb / (max(max(0.0f, rgb.r), max(rgb.g, rgb.b)) + 1.0f);
}

float TsrPerceivedLuma(float3 rgb)
{
    const float y = dot(rgb, float3(0.2126f, 0.7152f, 0.0722f));
    return y <= 216.0f / 24389.0f ? y * (24389.0f / 27.0f) : pow(max(y, 0.0f), 1.0f / 3.0f) * 116.0f - 16.0f;
}

// 잠금 판정에 쓰는 밝기 (FSR2 ComputeLockInputLuma): 노출 → 톤매핑 → 지각 밝기 → 1/6 제곱
float TsrLockInputLuma(float3 rgb)
{
    return pow(max(TsrPerceivedLuma(TsrTonemap(max(rgb, 0.0f) * tsrExtra.x)), 0.0f), 1.0f / 6.0f);
}

#endif // SHERLOCK_TSR_HLSLI
