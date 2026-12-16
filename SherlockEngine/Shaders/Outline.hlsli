// 선택 외곽선 (docs/features/rhi-features/rhi-features-plan.html 2단계, docs/study/stencil-outline-study.html).
// 같은 오브젝트를 두 번 그림:
// 찍기(두께 0, 스텐실에 1 을 씀, 색 없음) → 외곽선(법선 방향으로 부풀림, 스텐실이 1 이 아닌 곳만 색).
// 톤 패스 뒤 최종 출력에 그리므로 TAA 지터가 없는 행렬(unjitteredViewProj)을 씀 —
// 지터가 걸린 행렬이면 선이 프레임마다 반 픽셀 흔들림.
//
//   b4 Outline (Layout_Outline, VS·PS).
//     후처리 b4·UI b4 와 같은 번호지만 한 패스에 같이 묶이지 않음 (b9·b13 공유와 같은 규칙).
#ifndef SHERLOCK_OUTLINE_HLSLI
#define SHERLOCK_OUTLINE_HLSLI

#include "Mesh.hlsli"

cbuffer Outline : register(b4)
{
    float4 outlineColor;    // rgb = 선 색 (선형 — 출력 RTV 가 sRGB 면 하드웨어가 인코딩), a = 미사용
    float4 outlineParams;   // x = 두께 (픽셀, 0 = 찍기: 부풀리지 않음), yz = 출력 크기 (픽셀), w = 미사용
}

// 클립 좌표 clip 을 화면에 투영한 법선 방향으로 outlineParams.x 픽셀만큼 밂.
// w 를 곱해서 원근 나눗셈 뒤 거리와 상관없이 같은 픽셀 수가 됨.
// 법선이 시선과 평행하면(화면 방향 길이 0) 밀지 않음.
// 조기 return 대신 곱으로 끔 — fxc 가 분기 뒤 값을 "초기화되지 않았을 수 있음"(X4000)으로 경고하지 않게.
float4 ExtrudeOutline(float4 clip, float3 worldNormal)
{
    const float width = max(outlineParams.x, 0.0f);
    const float2 screenSize = max(outlineParams.yz, 1.0f);
    // 방향(w = 0)을 투영하면 클립 공간의 방향. x·y 축의 픽셀 크기가 다르므로(종횡비) 픽셀 단위로 바꾼 뒤 정규화함.
    const float2 dirClip = mul(float4(worldNormal, 0.0f), unjitteredViewProj).xy;
    const float2 dirPixels = dirClip * screenSize;
    const float len = length(dirPixels);
    const float2 dir = len > 1.0e-5f ? dirPixels / len : float2(0.0f, 0.0f);
    const float2 offsetNdc = dir * width * 2.0f / screenSize;   // NDC 는 화면 폭이 2
    return float4(clip.xy + offsetNdc * clip.w, clip.zw);
}

struct OutlineVSInput
{
    float3 position : POSITION;
    float3 normal : NORMAL0;
};

#endif
