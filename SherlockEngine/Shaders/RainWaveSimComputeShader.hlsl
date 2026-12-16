// 웅덩이 파동 한 걸음
// (docs/features/puddle-water/puddle-water-plan.html 3.4·3.5, Graphics/RendererRainWaves.cpp DispatchRainWaves).
//
//   h[n+1] = h[n] + d · (h[n] − h[n−1]) + k · (h좌 + h우 + h앞 + h뒤 − 4 · h[n])
//   k = (c·Δt/Δx)², d = 0.25^(Δt/반감기)
//
// 그 뒤 발마다 깊이 × (exp(−거리² / r²) − 0.5 · exp(−거리² / (2r²))) 만큼 뺌 —
// 가운데를 깎고 둘레를 같은 부피만큼 올리는 가우스 차임.
// h[n+1] 에 더하는 값(빼는 것도 포함)은 높이가 아니라 속도를 주는 셈이라,
// 부피가 0 이 아니면 평균 높이 (파동 방정식이 되돌리지 않는 성분) 가 걸음마다 쌓여 웅덩이 전체가 가라앉음.
// 넓이 적분: πr² − 0.5 · 2πr² = 0.
//
// 웅덩이가 아닌 칸 (노이즈 마스크 < 0.5) 과 격자 가장자리 한 칸은 높이 0 으로 묶음 —
// 이웃이 그 칸을 0 으로 읽으므로 벽이 되어 파동이 튕김.
//
// 격자가 옮겨지면 두 텍스처를 각자 쓰였을 때의 격자에서 지금 격자로 밀어 읽어 파동이 월드에 붙어 있음.
// h[n] 은 waveShift.xy, h[n−1] 은 한 걸음 더 전의 이동까지 더한 waveShift.zw 만큼 밀며, 밀려 들어온 가장자리는 0.
#include "RainWave.hlsli"

Texture2D<float> waveCurrent : register(t45);    // h[n]
Texture2D<float> wavePrevious : register(t46);   // h[n−1]
RWTexture2D<float> waveNext : register(u0);      // h[n+1]

float LoadWave(Texture2D<float> heights, int2 q, int resolution)
{
    float h = 0.0f;
    if (waveSim.w < 0.5f && all(q >= 0) && all(q < resolution))
    {
        h = heights.Load(int3(q, 0));
    }
    return h;
}

[numthreads(8, 8, 1)]
void CS_RainWaveSim(uint3 id : SV_DispatchThreadID)
{
    const int resolution = int(waveGrid.w);
    const int2 p = int2(id.xy);
    if (any(p >= resolution)) return;

    const float2 xz = waveGrid.xy + (float2(p) + 0.5f) * waveGrid.z;
    bool wall = any(p == 0) || any(p == resolution - 1);
    if (!wall)
    {
        wall = !(rainSurface.y > 0.0f && RainPuddleNoise(xz, rainSurface.y) >= 0.5f);
    }

    float h = 0.0f;
    if (!wall && waveSim.w < 1.5f)
    {
        const int2 q = p + waveShift.xy;
        const float current = LoadWave(waveCurrent, q, resolution);
        const float previous = LoadWave(wavePrevious, p + waveShift.zw, resolution);
        const float neighbors = LoadWave(waveCurrent, q + int2(-1, 0), resolution) + LoadWave(waveCurrent, q + int2(1, 0), resolution)
                              + LoadWave(waveCurrent, q + int2(0, -1), resolution) + LoadWave(waveCurrent, q + int2(0, 1), resolution);
        h = current + waveSim.y * (current - previous) + waveSim.x * (neighbors - 4.0f * current);
        const uint feet = min(uint(waveSim.z), kMaxRainWaveFeet);
        for (uint f = 0; f < feet; ++f)
        {
            const float4 foot = waveFeet[f];
            const float2 offset = xz - foot.xy;
            const float distance2 = dot(offset, offset);
            const float r2 = foot.z * foot.z;
            if (distance2 < 18.0f * r2)   // 3√2 r 밖은 넓은 가우스도 exp(−9) ≈ 0.0001 — 건너뜀
            {
                h -= foot.w * (exp(-distance2 / r2) - 0.5f * exp(-0.5f * distance2 / r2));
            }
        }
    }
    waveNext[p] = h;
}
