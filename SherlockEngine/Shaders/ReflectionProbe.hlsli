#ifndef SHERLOCK_REFLECTION_PROBE_HLSLI
#define SHERLOCK_REFLECTION_PROBE_HLSLI

#include "Lighting.hlsli"   // b0 probeParams·probeData, environmentSampler (s5)

// 로컬 리플렉션 프로브 조회
// (docs/features/puddle-water/reflection-probe-plan.html 3.1~3.5, Graphics/RendererReflectionProbe.cpp).
// 반사 사슬: SSR → 프로브 → 하늘. 이 파일은 "프로브 → 하늘" 단계를 맡음.
// 하늘 반사 P · I (프리필터 큐브 × IBL 세기) 를 받아,
// 프로브가 덮는 몫을 프로브 색으로 바꾼 값과의 차이 (델타) 를 돌려줌.
// 부르는 쪽은 프로브 수가 0 이면 부르지 않음 — 프로브가 없는 씬은 예전과 비트 단위로 같음.
//
// t47: 큐브 배열. rgb = 장면 색 × 물체 마스크 (premultiplied), a = 마스크 (1 = 물체, 0 = 하늘).
// 밉 m 의 거칠기 = m / probeParams.y.
// b0 probeData[3i .. 3i+2] = (상자 최소 xyz, 섞임 거리), (상자 최대 xyz, 세기), (찍은 자리 xyz, 큐브 번호).
// 상자 부피가 작은 순.

#define MAX_REFLECTION_PROBES 8   // ShaderConstants.h 의 kMaxReflectionProbes 와 같아야 함

TextureCubeArray<float4> reflectionProbeMap : register(t47);

// 프로브를 앞에서부터 "남은 몫" 으로 섞음 (계획 3.5).
// 무게 w = saturate(1 − 상자 밖 거리 / 섞임 거리), 각 프로브의 몫 = w × 남은 몫 (지날 때마다 남은 몫은 (1 − w) 배).
//   color     = Σ 몫 · probe.rgb · 세기
//   coverage  = Σ 몫 · probe.a (물체가 덮은 몫. 나머지 1 − coverage 는 하늘이 받음)
//   weight    = Σ 몫 (디버그 뷰 26 R)
// 방향은 박스 투영 (계획 3.2): 셰이딩 점 P 에서 R 로 나가 상자 벽에 닿는 점 H, 읽는 방향 = H − 찍은 자리.
void SampleReflectionProbes(float3 worldPosition, float3 R, float roughness, out float3 color, out float coverage, out float weight)
{
    color = float3(0.0f, 0.0f, 0.0f);
    coverage = 0.0f;
    weight = 0.0f;
    const uint count = min((uint)probeParams.x, (uint)MAX_REFLECTION_PROBES);
    const float lod = roughness * probeParams.y;
    // 0 으로 나누기를 피함 (성분이 0 이면 그 축의 벽에는 닿지 않음 → 아주 먼 t)
    const float3 safeR = float3(abs(R.x) < 1e-6f ? 1e-6f : R.x, abs(R.y) < 1e-6f ? 1e-6f : R.y, abs(R.z) < 1e-6f ? 1e-6f : R.z);
    const float3 invR = 1.0f / safeR;
    float remaining = 1.0f;
    [loop]
    for (uint i = 0; i < count; ++i)
    {
        const float4 a = probeData[3 * i];
        const float4 b = probeData[3 * i + 1];
        const float4 c = probeData[3 * i + 2];
        const float3 boxMin = a.xyz;
        const float3 boxMax = b.xyz;
        // 영향 범위 = 상자를 섞임 거리만큼 넓힌 것. 상자 안은 1
        const float outside = length(max(max(boxMin - worldPosition, worldPosition - boxMax), 0.0f));
        const float w = a.w > 0.0f ? saturate(1.0f - outside / a.w) : (outside > 0.0f ? 0.0f : 1.0f);
        if (w <= 0.0f) continue;

        // 슬랩: 축마다 앞쪽 벽까지의 t 중 가장 작은 것 = 상자를 나가는 점 (점이 상자 안일 때).
        // 밖이면 음수일 수 있어 0 으로 자름
        const float3 tA = (boxMax - worldPosition) * invR;
        const float3 tB = (boxMin - worldPosition) * invR;
        const float3 tFar = max(tA, tB);
        const float t = max(min(min(tFar.x, tFar.y), tFar.z), 0.0f);
        const float3 direction = worldPosition + R * t - c.xyz;

        const float4 probe = reflectionProbeMap.SampleLevel(environmentSampler, float4(direction, c.w), lod);
        const float share = w * remaining;
        color += probe.rgb * (b.w * share);
        coverage += probe.a * share;
        weight += share;
        remaining *= 1.0f - w;
        if (remaining <= 0.0f) break;
    }
}

// 하늘 반사 skySpecular (= P · I, 거울 방향 R 로 읽은 값) 를 프로브로 바꿀 때 더할 값 (계획 3.4):
//   E = color + (1 − coverage) · skySpecular  →  E − skySpecular = color − coverage · skySpecular
// 하늘 몫은 박스 투영하지 않은 원래 R 로 읽은 값 그대로 (하늘은 무한히 멂).
float3 ReflectionProbeDelta(float3 worldPosition, float3 R, float roughness, float3 skySpecular)
{
    float3 color;
    float coverage;
    float weight;
    SampleReflectionProbes(worldPosition, R, roughness, color, coverage, weight);
    return color - coverage * skySpecular;
}

bool ReflectionProbesActive()
{
    return probeParams.x > 0.5f;
}

#endif
