// 머리카락 셰이딩 (docs/plan/character-materials-plan.html 3.2~3.4, 4.8). BasicHairPixelShader.hlsl (SHERLOCK_HAIR 를 정의한
// BasicPixelShader.hlsl 변형) 만 include 함. 머리카락 재질은 G-buffer 에 오지 않고 (CanUseDeferred) 디퍼드 프레임에서도 포워드로 그려짐.
//
// 반사: Scheuermann (ATI, 2004) 의 두 갈래 Kajiya-Kay. 가닥 방향 T 를 노멀 쪽으로 hairShift.x·y 만큼 기울인 두 접선으로
//   K(T, H) = smoothstep(−1, 0, T·H) · sin(T, H)^n,   sin(T, H) = sqrt(1 − (T·H)²)
//   1차 (표면 R)   F0 · c(n₁) · K(T₁, H)       — 흰 하이라이트. 프레넬을 시선·하프 벡터 각으로 키우지 않음 — 원통은 어느 방향에서 봐도
//                                              가닥 둘레의 어딘가가 수직에 가까워서, 스치는 각의 Schlick 값을 쓰면 실루엣 전체가 회색으로 뜸
//   2차 (TRT)     albedo · c(n₂) · K(T₂, H)   — 머리 색이 묻은 넓은 하이라이트, n₂ = n₁ / 4
//   c(n) = 0.2 · sqrt(n + 2): K 는 T 에 수직인 큰 원을 따라 폭 ∝ 1/√n 인 띠라서, 구 위 적분이 약 √n 에 반비례함 — 그 근사 정규화에
//   조도 관례의 π 를 곱한 값. (Blinn-Phong 의 (n + 2)/2 를 쓰면 띠 전체가 점 하이라이트만큼 밝아져 머리카락이 하얗게 날아감.)
//   n₁ = 2 / α² − 2 (α = 거칠기², Blinn-Phong 과 GGX 의 대응), 1 ~ 2048 로 자름.
// 확산: 감싸는 확산 albedo · saturate(N·L · 0.75 + 0.25) (Scheuermann 의 lerp(0.25, 1, N·L) — 가는 가닥은 빛 반대쪽도 조금 밝음).
//   반사도 같은 계수를 곱해 빛 반대쪽 면에 하이라이트가 뜨지 않게 함.
// 투과 (3.3): 빛이 머리카락 뒤에서 올 때 가장자리가 밝아지는 TT 의 근사.
//   투과 = 투과 세기 (subsurfaceTexture.r × hairTransmission) · sqrt(albedo) · saturate(−L·V)^6
//   그림자를 곱하므로 머리 뒤에 가려진 빛은 새어 나오지 않음.
// 환경광: 기존 ShadeEnvironment 에 거칠기를 30 % 올린 표면을 넘김 (가닥 다발은 한 방향 거울보다 흐린 반사).
// 디더 알파 (3.4): b0 aoParams.z = 1 (TAA 가 켜진 뷰 + 설정) 이면 알파 문턱값을 픽셀·프레임마다 바뀌는 잡음으로 — TAA 가 섞어
//   가장자리가 반투명처럼 보임. 잡음 범위는 0 ~ 2 × alphaCutoff: 알파가 alphaCutoff 인 픽셀은 절반만 덮고, 2 × alphaCutoff
//   이상인 가닥 안쪽은 뚫리지 않음 (0 ~ 1 로 두면 가닥 안쪽까지 뚫려, 밝은 피부 위에서 TAA 가 다 섞지 못한 분홍 점과 지글거림이 남음).
//   0 이면 알파 컷아웃 문턱값 그대로.
#ifndef SHERLOCK_HAIR_HLSLI
#define SHERLOCK_HAIR_HLSLI

struct HairData
{
    float3 tangent;       // 가닥 방향 (월드, 셰이딩 노멀에 직교)
    float transmission;   // 투과 세기 (텍스처 × hairTransmission)
};

// 알파 문턱값. 잡음은 Interleaved Gradient Noise (Jimenez 2014) — 프레임마다 픽셀 좌표를 5.588238 씩 밀어 8 프레임 위상
// (temporalParams.w, 지터와 같은 위상) 마다 다른 무늬가 나옴. 범위 0 ~ 2 × alphaCutoff (위 머리말).
float HairAlphaThreshold(float2 pixel)
{
    const float2 p = floor(pixel) + 5.588238f * temporalParams.w;
    const float noise = frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
    return aoParams.z > 0.5f ? noise * 2.0f * alphaCutoff : alphaCutoff;
}

// 가닥 방향: 방향 맵(탄젠트 공간 RG, 0..1 → −1..1)이 있으면 그 방향, 없으면 +V (탄젠트 프레임의 B). 머리카락 카드는 보통 가닥이
// V 를 따라 놓임 (Celeste 머리카락도 V — +U 로 두면 하이라이트가 가닥을 따라 세로로 늘어짐). 셰이딩 노멀에 직교화.
// 탄젠트 프레임은 EvaluateMaterialSurface 와 같은 식.
HairData EvaluateHair(VSOutput input, SurfaceData s)
{
    const float3 N = s.geometricNormal;
    const float3 T = SafeNormalize(input.tangent.xyz - N * dot(N, input.tangent.xyz), float3(1.0f, 0.0f, 0.0f));
    const float3 B = cross(N, T) * input.tangent.w;
    const float2 d = hairDirectionTexture.Sample(albedoSampler, input.uv).rg * 2.0f - 1.0f;
    const float3 direction = hairDirectionMap > 0.5f ? d.x * T + d.y * B : B;

    HairData h;
    h.tangent = SafeNormalize(direction - s.normal * dot(s.normal, direction), B);
    h.transmission = subsurfaceTexture.Sample(albedoSampler, input.uv).r * hairTransmission;
    return h;
}

float HairStrandSpecular(float3 T, float3 H, float exponent)
{
    const float TdotH = dot(T, H);
    const float sinTH = sqrt(saturate(1.0f - TdotH * TdotH));
    return smoothstep(-1.0f, 0.0f, TdotH) * pow(sinTH, exponent);
}

float HairExponent(float roughness)
{
    const float alpha = roughness * roughness;
    return clamp(2.0f / max(alpha * alpha, 1.0e-4f) - 2.0f, 1.0f, 2048.0f);
}

// 조명 하나 (그림자 포함). 입사 방향·거리 감쇠·스팟 원뿔은 ShadeLight 와 같은 식.
float3 ShadeHairLight(SurfaceData s, HairData h, LightData light, float3 worldPosition, float3 viewDirection)
{
    float3 surfaceToLight = float3(0.0f, 1.0f, 0.0f);
    float attenuation = 1.0f;
    float distanceToLight = 0.0f;
    if (light.type == LIGHT_DIRECTIONAL)
    {
        surfaceToLight = SafeNormalize(-light.direction, float3(0.0f, 1.0f, 0.0f));
    }
    else
    {
        const float3 toLight = light.position - worldPosition;
        distanceToLight = length(toLight);
        surfaceToLight = SafeNormalize(toLight, float3(0.0f, 1.0f, 0.0f));
        attenuation = CalculateDistanceAttenuation(light, distanceToLight);
        if (light.type == LIGHT_SPOT)
        {
            const float3 lightDirection = SafeNormalize(light.direction, float3(0.0f, -1.0f, 0.0f));
            const float coneCos = dot(lightDirection, -surfaceToLight);
            const float coneWidth = max(light.innerConeCos - light.outerConeCos, EPSILON);
            attenuation *= saturate((coneCos - light.outerConeCos) / coneWidth);
        }
    }

    float3 result = float3(0.0f, 0.0f, 0.0f);
    if (attenuation > 0.0f)
    {
        attenuation *= ShadowForLight(light, worldPosition, s.geometricNormal, s.normal - s.geometricNormal, distanceToLight);
        const float3 radiance = light.color * max(light.intensity, 0.0f) * attenuation;

        const float wrap = saturate(dot(s.normal, surfaceToLight) * 0.75f + 0.25f);
        const float3 halfVector = SafeNormalize(surfaceToLight + viewDirection, s.normal);
        const float n1 = HairExponent(s.roughness);
        const float n2 = max(n1 * 0.25f, 1.0f);
        const float3 T1 = SafeNormalize(h.tangent + hairShift.x * s.normal, h.tangent);
        const float3 T2 = SafeNormalize(h.tangent + hairShift.y * s.normal, h.tangent);
        const float3 primary = s.F0 * (0.2f * sqrt(n1 + 2.0f) * HairStrandSpecular(T1, halfVector, n1));
        const float3 secondary = s.albedo * (0.2f * sqrt(n2 + 2.0f) * HairStrandSpecular(T2, halfVector, n2));
        const float3 diffuse = s.albedo * (1.0f - s.metallic);
        const float back = saturate(dot(-surfaceToLight, viewDirection));
        const float3 transmitted = h.transmission * sqrt(s.albedo) * pow(back, 6.0f);
        result = ((diffuse + primary + secondary) * wrap + transmitted) * radiance;
    }
    return result;
}

// ShadeLights 와 같은 순회 (클러스터드면 방향광 전부 + 이 픽셀 클러스터의 지역광, 아니면 전부).
float3 ShadeHairLights(SurfaceData s, HairData h, float3 worldPosition, float3 viewDirection, float2 pixel, float viewZ, float3 color)
{
    [branch]
    if (clusterParams.x > 0.5f)
    {
        const uint dirCount = min(directionalCount, lightCount);
        [loop]
        for (uint i = 0; i < dirCount; ++i)
        {
            color += ShadeHairLight(s, h, lights[i], worldPosition, viewDirection);
        }
        const uint2 cell = clusterGrid[ClusterIndex(pixel, viewZ)];
        [loop]
        for (uint j = 0; j < cell.y; ++j)
        {
            color += ShadeHairLight(s, h, lights[clusterLightIndices[cell.x + j]], worldPosition, viewDirection);
        }
    }
    else
    {
        [loop]
        for (uint i = 0; i < lightCount; ++i)
        {
            color += ShadeHairLight(s, h, lights[i], worldPosition, viewDirection);
        }
    }
    return color;
}

// 환경광용 표면: 거칠기만 30 % 올림.
SurfaceData HairEnvironmentSurface(SurfaceData s)
{
    SurfaceData e = s;
    e.roughness = lerp(s.roughness, 1.0f, 0.3f);
    return e;
}

#endif // SHERLOCK_HAIR_HLSLI
