// 젖음과 스페큘러 AA (MaterialSurface.hlsli 에서 옮김, docs/features/decal/decal-plan.html 2단계).
// 재질 PS (EvaluateMaterialSurface) 와 디퍼드 데칼 PS (DecalPixelShader.hlsl) 가 같이 씀 —
// 데칼이 G-buffer 에 쓰는 값도 재질과 같은 식으로 젖어야 비 오는 바닥에서 튀지 않음.
// 쓰는 자원은 b0 (rain*·shadowExtra) 와 t24 (비 차폐 맵)·t43 (웅덩이 파동), 모두 프레임 셋.
#ifndef SHERLOCK_WETNESS_HLSLI
#define SHERLOCK_WETNESS_HLSLI

#include "Rain.hlsli"

#ifndef RAIN_NO_WETNESS
// 젖음 (Lagarde, "Water drop 2a — Dynamic rain and its effects").
// 다공성 면은 물이 스며 확산이 어두워지고, 표면에 얇은 물막이 생겨 거칠기가 내려감.
// 금속은 스며들지 않으므로 어두워지지 않음.
// 웅덩이는 물이 표면을 덮은 것 — 아주 매끈한 유전체 (물 F0 ≈ 0.02).
// SurfaceData 가 다 채워지기 전(F0 를 구하기 전)에 부르므로 필요한 멤버를 따로 받음.
// wet = puddle = 0 이면 그대로.
void ApplyWetness(inout float3 albedo, inout float metallicValue, inout float roughnessValue, float wet, float puddle)
{
    const float porous = 1.0f - metallicValue;
    albedo *= lerp(1.0f, 0.45f, wet * porous);
    roughnessValue = lerp(roughnessValue, min(roughnessValue, 0.12f), wet * 0.85f);
    // 웅덩이: 물이 바닥색을 더 어둡게 덮고 (반사가 대부분), 금속성도 덮음
    albedo *= lerp(1.0f, 0.6f, puddle);
    metallicValue = lerp(metallicValue, 0.0f, puddle);
    roughnessValue = lerp(roughnessValue, 0.03f, puddle);
}

float3 ApplyWetNormal(float3 normal, float3 geometricNormal, float3 worldPosition, float wet, float puddle)
{
    float3 n = normal;
    if (wet > 0.0f)
    {
        n = SafeNormalize(lerp(normal, geometricNormal, puddle), geometricNormal);
        // 물결: 위를 보는 젖은 면 (웅덩이에서 가장 셈). 기울기를 월드 xz 에 더함
        const float up = saturate((geometricNormal.y - 0.7f) / 0.3f);
        const float weight = up * saturate(wet * 2.0f - 1.0f) * lerp(0.4f, 1.0f, puddle);
        if (weight > 0.0f)
        {
            const float2 slope = RainRipple(worldPosition) * weight;
            n = SafeNormalize(n + float3(slope.x, 0.0f, slope.y), geometricNormal);
        }
        // 웅덩이 파동 (docs/features/puddle-water/puddle-water-plan.html 4.4): 웅덩이에만 (젖은 면은 더하지 않음)
        if (puddle > 0.0f && rainWave.w > 0.0f)
        {
            const float2 slope = RainWaveSlope(worldPosition.xz) * puddle;
            n = SafeNormalize(n + float3(slope.x, 0.0f, slope.y), geometricNormal);
        }
    }
    return n;
}
#endif

// 스페큘러 AA (Tokuyoshi·Kaplanyan 2019 "Improved Geometric Specular Antialiasing").
// (docs/features/taa-adaptive/taa-flicker-detection-plan.html 12장)
// 픽셀 안에서 노멀이 바뀌는 만큼(화면 미분) 하이라이트 로브를 넓힘: α² += min(2σ²(|∂n/∂x|² + |∂n/∂y|²), κ).
// du·dv 는 호출하는 쪽이 균일한 흐름에서 구함.
float SpecularAntiAliasing(float roughness, float3 du, float3 dv, float scale)
{
    const float kernel = min(2.0f * shadowExtra.y * (dot(du, du) + dot(dv, dv)), shadowExtra.z) * scale;
    const float a = roughness * roughness;   // GGX α
    return sqrt(sqrt(saturate(a * a + kernel)));
}

#endif // SHERLOCK_WETNESS_HLSLI
