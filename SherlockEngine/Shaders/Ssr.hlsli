// 화면 공간 반사 (SSR) 공용 선언.
// (docs/features/puddle-water/puddle-water-plan.html 3.1·3.2, Graphics/RendererSsr.cpp)
// 두 셰이더가 include 함:
//   SsrTraceComputeShader    반사 광선 추적 → ssrColor (rgb = 맞은 자리의 hdr 색, a = 신뢰도)
//   SsrCompositePixelShader  큐브맵 반사를 SSR 색으로 바꿔치기 (hdr 가산)
// 슬롯은 셰이더마다 자기 것만 선언함 (추적 = Layout_SsrTrace, 합성 = 프레임 + G-buffer + Layout_SsrComposite).
#ifndef SHERLOCK_SSR_HLSLI
#define SHERLOCK_SSR_HLSLI

#include "Common.hlsli"

// b4: Graphics/ShaderConstants.h SsrConstants 와 바이트 단위로 같음. 길이는 월드 m.
cbuffer SsrConstants : register(b4)
{
    float4 ssrTrace;    // x = 걸음 수, y = 최대 거리, z = 두께, w = 거칠기 상한
    float4 ssrFade;     // x = 세기, y = 가장자리 페이드 (화면 몫), z = 거칠기 페이드 시작, w = 두께를 키우기 시작하는 뷰 거리 (0 = 키우지 않음)
    float4 ssrJitter;   // x = 지터 씨앗 (프레임 번호, TAA 가 꺼지면 0), y = 지터 켬, z = 디버그 뷰 24, w = 비움
};

#endif // SHERLOCK_SSR_HLSLI
