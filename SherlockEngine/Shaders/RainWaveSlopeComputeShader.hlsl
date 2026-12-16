// 웅덩이 파동 기울기
// (docs/features/puddle-water/puddle-water-plan.html 4.3·4.4, Graphics/RendererRainWaves.cpp DispatchRainWaves).
// 최신 높이에서 중앙 차분으로 기울기를 구해 기울기·높이 텍스처 (프레임 셋 t43) 에 씀:
// r = ∂h/∂x, g = ∂h/∂z, b = 높이 (m), a = 0.
// 재질 PS (Rain.hlsli RainWaveSlope) 가 노멀에 (−∂h/∂x, 0, −∂h/∂z) 를 더함.
#include "RainWave.hlsli"

Texture2D<float> waveHeight : register(t45);
RWTexture2D<float4> waveSlopeOut : register(u0);

[numthreads(8, 8, 1)]
void CS_RainWaveSlope(uint3 id : SV_DispatchThreadID)
{
    const int resolution = int(waveGrid.w);
    const int2 p = int2(id.xy);
    if (any(p >= resolution)) return;
    const int2 hi = resolution - 1;
    const float h = waveHeight.Load(int3(p, 0));
    const float left = waveHeight.Load(int3(clamp(p + int2(-1, 0), 0, hi), 0));
    const float right = waveHeight.Load(int3(clamp(p + int2(1, 0), 0, hi), 0));
    const float back = waveHeight.Load(int3(clamp(p + int2(0, -1), 0, hi), 0));
    const float front = waveHeight.Load(int3(clamp(p + int2(0, 1), 0, hi), 0));
    const float2 slope = float2(right - left, front - back) / (2.0f * waveGrid.z);
    waveSlopeOut[p] = float4(slope, h, 0.0f);
}
