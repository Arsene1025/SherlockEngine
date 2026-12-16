// 웅덩이 파동 공통 (docs/features/puddle-water/puddle-water-plan.html 3.4, Graphics/RendererRainWaves.cpp).
// 시뮬레이션·기울기 컴퓨트 셰이더가 include.
#ifndef SHERLOCK_RAIN_WAVE_HLSLI
#define SHERLOCK_RAIN_WAVE_HLSLI

#define RAIN_WAVE_SIM          // Rain.hlsli 의 t43 선언·RainWaveSample 을 뺌 (t43 은 프레임 셋 PS 슬롯)
#include "Rain.hlsli"          // RainPuddleNoise, b0 rainSurface (웅덩이 양)

static const uint kMaxRainWaveFeet = 32;   // ShaderConstants.h 의 kMaxRainWaveFeet 와 같아야 함

// b4 RainWaveConstants (ShaderConstants.h).
// 격자 칸 (i, j) 의 가운데 = waveGrid.xy + (i + 0.5, j + 0.5) · waveGrid.z.
cbuffer RainWaveConstants : register(b4)
{
    float4 waveGrid;    // xy = 격자 최소 모서리 월드 xz, z = 칸 크기 (m), w = 해상도 (칸)
    float4 waveSim;     // x = k = (c·Δt/Δx)², y = d = 0.25^(Δt/반감기), z = 발 개수, w = 방식 (0 보통, 1 이번·이전 높이를 0 으로 봄 = 초기화 첫 걸음, 2 = 0 만 씀)
    int4 waveShift;     // xy = h[n] 을 밀어 읽을 칸, zw = h[n−1] 을 밀어 읽을 칸 (새 칸 i 는 그 텍스처의 칸 i + shift)
    float4 waveFeet[kMaxRainWaveFeet];   // xy = 발 월드 xz, z = 가우스 반지름 (m), w = 이번 걸음에 깎는 깊이 (m)
};

#endif
