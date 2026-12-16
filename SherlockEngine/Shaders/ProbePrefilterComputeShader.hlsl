// 반사 프로브 ② 프리필터
// (docs/features/puddle-water/reflection-probe-plan.html 3.3,
//  Graphics/RendererReflectionProbe.cpp CaptureReflectionProbe).
// 원본 큐브 (복사가 쓴 것, 밉 kProbeMips) 를 읽어 프로브 큐브 배열의 이 프로브 6 면 전체에 밉 하나를 씀.
// 밉 m 의 거칠기 r = m / (밉 수 − 1).
//   밉 0: 원본 그대로 (거울)
//   밉 1 이상: 텍셀 방향 N, V = R = N (split-sum 근사, Karis 2013).
//              GGX (α = r²) 로 하프 벡터 H 를 Hammersley 표본 수만큼 뽑아
//              L = reflect(−N, H) 의 원본 값을 N·L 무게로 평균.
//              표본 밉은 filtered importance sampling (Křivánek·Colbert 2008):
//              Ωp = 원본 밉 0 텍셀 입체각, pdf = D / 4 (V = N),
//              Ωs = 1 / (표본 수 · pdf), lod = 0.5 · log2(Ωs / Ωp) + 1.
// rgb (premultiplied) 와 a (물체 마스크) 를 같은 무게로 평균하므로 셰이더의 "물체 몫 / 하늘 몫" 이 거칠기마다 맞음.

cbuffer ProbeConstants : register(b4)
{
    uint probeFace;          // 안 씀 (z = 면)
    uint probeMip;
    uint probeSize;          // 이 밉의 한 변
    uint probeFirstSlice;    // 배열에서 이 프로브의 첫 장 = 6 × 큐브 번호
    float probeRoughness;
    float probeSampleCount;
    float probeSourceTexelSolidAngle;
    float probeSourceMaxLod;
};

TextureCube<float4> probeRadiance : register(t0);
SamplerState probeSampler : register(s0);
RWTexture2DArray<float4> probeArray : register(u0);   // 배열의 이 밉 (z = 6 × 큐브 + 면)

static const float PI = 3.14159265f;

// D3D 큐브 관례: 면 텍셀 (s, t) ∈ [−1, 1] (t 는 아래로) → 방향
float3 FaceDirection(uint face, float2 st)
{
    if (face == 0) return float3(1.0f, -st.y, -st.x);
    if (face == 1) return float3(-1.0f, -st.y, st.x);
    if (face == 2) return float3(st.x, 1.0f, st.y);
    if (face == 3) return float3(st.x, -1.0f, -st.y);
    if (face == 4) return float3(st.x, -st.y, 1.0f);
    return float3(-st.x, -st.y, -1.0f);
}

float2 Hammersley(uint i, uint count)
{
    return float2((float)i / (float)count, (float)reversebits(i) * 2.3283064365386963e-10f);
}

[numthreads(8, 8, 1)]
void CS_ProbePrefilter(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= probeSize || id.y >= probeSize) return;
    const uint face = id.z;
    const float2 st = (float2(id.xy) + 0.5f) / (float)probeSize * 2.0f - 1.0f;
    const float3 N = normalize(FaceDirection(face, st));
    const uint3 target = uint3(id.xy, probeFirstSlice + face);

    if (probeMip == 0)
    {
        probeArray[target] = probeRadiance.SampleLevel(probeSampler, N, 0.0f);
        return;
    }

    const float alpha = probeRoughness * probeRoughness;
    const float alpha2 = alpha * alpha;
    const float3 up = abs(N.y) < 0.999f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 tangentX = normalize(cross(up, N));
    const float3 tangentY = cross(N, tangentX);
    const uint count = (uint)probeSampleCount;

    float4 sum = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float weight = 0.0f;
    [loop]
    for (uint i = 0; i < count; ++i)
    {
        const float2 xi = Hammersley(i, count);
        const float phi = 2.0f * PI * xi.x;
        const float cosTheta = sqrt((1.0f - xi.y) / (1.0f + (alpha2 - 1.0f) * xi.y));
        const float sinTheta = sqrt(saturate(1.0f - cosTheta * cosTheta));
        const float3 H = tangentX * (sinTheta * cos(phi)) + tangentY * (sinTheta * sin(phi)) + N * cosTheta;
        const float3 L = 2.0f * dot(N, H) * H - N;
        const float NdotL = dot(N, L);
        if (NdotL <= 0.0f) continue;

        // V = N 이면 N·H = V·H → pdf = D · N·H / (4 · V·H) = D / 4
        const float NdotH = cosTheta;
        const float d = NdotH * NdotH * (alpha2 - 1.0f) + 1.0f;
        const float D = alpha2 / max(PI * d * d, 1e-6f);
        const float pdf = D * 0.25f;
        const float sampleSolidAngle = 1.0f / (probeSampleCount * max(pdf, 1e-6f));
        const float lod = clamp(0.5f * log2(sampleSolidAngle / probeSourceTexelSolidAngle) + 1.0f, 0.0f, probeSourceMaxLod);

        sum += probeRadiance.SampleLevel(probeSampler, L, lod) * NdotL;
        weight += NdotL;
    }
    probeArray[target] = weight > 0.0f ? sum / weight : float4(0.0f, 0.0f, 0.0f, 0.0f);
}
