// 머리카락 셰이딩 (docs/features/character-materials/character-materials-plan.html 3.2~3.4, 4.8).
// 세 곳이 include 함 — BasicHairPixelShader.hlsl (SHERLOCK_HAIR 를 정의한 BasicPixelShader.hlsl 변형),
// G-buffer PS (GBufferPixelShader.hlsl), 라이팅 셰이더의 SHERLOCK_HAIR_DEFERRED 변형.
// 머리카락 재질은 디퍼드 프레임에서 설정 hairDeferred 가 켜져 있으면(기본) G-buffer 로 가고,
// 끄면 포워드로 그려짐 (CanUseDeferred).
//
// 반사: Scheuermann (ATI, 2004) 의 두 갈래 Kajiya-Kay.
// 가닥 방향 T 를 노멀 쪽으로 hairShift.x·y 만큼 기울인 두 접선으로 계산함:
//   K(T, H) = smoothstep(−1, 0, T·H) · sin(T, H)^n, sin(T, H) = sqrt(1 − (T·H)²)
//   1차 (표면 R)  F0 · c(n₁) · K(T₁, H) — 흰 하이라이트.
//                 프레넬을 시선·하프 벡터 각으로 키우지 않음 — 원통은 어느 방향에서 봐도 가닥 둘레의 어딘가가
//                 수직에 가까워서, 스치는 각의 Schlick 값을 쓰면 실루엣 전체가 회색으로 뜸.
//   2차 (TRT)     albedo · c(n₂) · K(T₂, H) — 머리 색이 묻은 넓은 하이라이트, n₂ = n₁ / 4
//   c(n) = 0.2 · sqrt(n + 2): K 는 T 에 수직인 큰 원을 따라 폭 ∝ 1/√n 인 띠라서,
//     구 위 적분이 약 √n 에 반비례함 — 그 근사 정규화에 조도 관례의 π 를 곱한 값.
//     (Blinn-Phong 의 (n + 2)/2 를 쓰면 띠 전체가 점 하이라이트만큼 밝아져 머리카락이 하얗게 날아감.)
//   n₁ = 2 / α² − 2 (α = 거칠기², Blinn-Phong 과 GGX 의 대응), 1 ~ 2048 로 자름.
// 확산: 감싸는 확산 albedo · saturate(N·L · 0.75 + 0.25)
//   (Scheuermann 의 lerp(0.25, 1, N·L) — 가는 가닥은 빛 반대쪽도 조금 밝음).
//   반사도 같은 계수를 곱해 빛 반대쪽 면에 하이라이트가 뜨지 않게 함.
// 투과 (3.3): 빛이 머리카락 뒤에서 올 때 가장자리가 밝아지는 TT 의 근사.
//   투과 = 투과 세기 (subsurfaceTexture.r × hairTransmission) · sqrt(albedo) · saturate(−L·V)^6
//   그림자를 곱하므로 머리 뒤에 가려진 빛은 새어 나오지 않음.
// 환경광: 기존 ShadeEnvironment 에 거칠기를 30 % 올린 표면을 넘김
//   (가닥 다발은 한 방향 거울보다 흐린 반사).
// 디더 알파 (3.4): b0 aoParams.z = 1 (TAA 가 켜진 뷰 + 설정) 이면 알파 문턱값을
//   픽셀·프레임마다 바뀌는 잡음으로 둠 — TAA 가 섞어 가장자리가 반투명처럼 보임.
//   0 이면 알파 컷아웃 문턱값 그대로 씀.
//   잡음 범위는 0 ~ 2 × alphaCutoff: 알파가 alphaCutoff 인 픽셀은 절반만 덮고,
//   2 × alphaCutoff 이상인 가닥 안쪽은 뚫리지 않음
//   (0 ~ 1 로 두면 가닥 안쪽까지 뚫려, 밝은 피부 위에서 TAA 가 다 섞지 못한 분홍 점과 지글거림이 남음).
//
// 디퍼드 (stage5-plan 3.7): G-buffer PS (GBufferPixelShader.hlsl) 도 이 파일을 include 해
// EvaluateHair·디더 문턱값을 쓰고, 라이팅 셰이더 (SHERLOCK_HAIR_DEFERRED 변형) 는
// SHERLOCK_HAIR_LIGHTING_ONLY 를 정의하고 include 함 — 재질 상수 (b3)·재질 텍스처를 읽는 함수
// (HairAlphaThreshold, EvaluateHair) 를 빼고 셰이딩만 씀.
// 그래서 셰이딩 함수는 재질 상수 대신 HairData 의 shift·model·scatter 를 읽음.
#ifndef SHERLOCK_HAIR_HLSLI
#define SHERLOCK_HAIR_HLSLI

struct HairData
{
    float3 tangent;       // 가닥 방향 (월드, 셰이딩 노멀에 직교)
    float transmission;   // 투과 세기 (텍스처 × hairTransmission)
    float2 shift;         // 재질 hairShift (Kajiya-Kay 두 갈래 기울임)
    float model;          // 재질 hairModel (0 Kajiya-Kay, 1 Marschner)
    float scatter;        // 재질 hairScatter (Marschner 다중 산란 배율)
};

// 가닥 방향을 G-buffer 에 각도 하나로 (stage5-plan 3.7).
// 가닥 방향은 셰이딩 노멀에 수직이므로, 노멀만으로 만든 정규 직교 기저
// (Duff 2017, "Building an Orthonormal Basis, Revisited") 의 두 축에 대한 각도면 됨.
// 기저는 n.z 의 부호가 바뀌는 곳에서 갈라지므로 G-buffer 쪽도 라이팅 패스가 읽을 노멀
// (GB1 에 FP16 으로 저장한 옥타헤드럴 값을 되살린 것) 로 기저를 만들어 양쪽이 같게 함.
void HairStrandBasis(float3 n, out float3 b1, out float3 b2)
{
    const float sign = n.z >= 0.0f ? 1.0f : -1.0f;
    const float a = -1.0f / (sign + n.z);
    const float b = n.x * n.y * a;
    b1 = float3(1.0f + sign * n.x * n.x * a, sign * b, -sign * n.x);
    b2 = float3(b, sign + n.y * n.y * a, -n.y);
}

// 각도 → 0..1 → 16 비트를 두 8 비트 칸 (GB4.b = 위, a = 아래) 으로
float2 EncodeHairStrand(float3 tangent, float3 normal)
{
    float3 b1, b2;
    HairStrandBasis(normal, b1, b2);
    const float angle01 = atan2(dot(tangent, b2), dot(tangent, b1)) * (0.5f / PI) + 0.5f;
    const uint q = min((uint)round(saturate(angle01) * 65535.0f), 65535u);
    return float2((float)(q >> 8), (float)(q & 255u)) / 255.0f;
}

float3 DecodeHairStrand(float2 encoded, float3 normal)
{
    float3 b1, b2;
    HairStrandBasis(normal, b1, b2);
    const uint q = (uint)round(encoded.x * 255.0f) * 256u + (uint)round(encoded.y * 255.0f);
    const float angle = ((float)q / 65535.0f - 0.5f) * (2.0f * PI);
    return cos(angle) * b1 + sin(angle) * b2;
}

#ifndef SHERLOCK_HAIR_LIGHTING_ONLY
// 알파 문턱값. 잡음은 Interleaved Gradient Noise (Jimenez 2014) — 프레임마다 픽셀 좌표를 5.588238 씩 밀어
// 8 프레임 위상 (temporalParams.w = 프레임 번호 % 8) 마다 다른 무늬가 나옴.
// 범위 0 ~ 2 × alphaCutoff (위 머리말).
float HairAlphaThreshold(float2 pixel)
{
    const float2 p = floor(pixel) + 5.588238f * temporalParams.w;
    const float noise = frac(52.9829189f * frac(dot(p, float2(0.06711056f, 0.00583715f))));
    return aoParams.z > 0.5f ? noise * 2.0f * alphaCutoff : alphaCutoff;
}

// 가닥 방향: 방향 맵(탄젠트 공간 RG, 0..1 → −1..1)이 있으면 그 방향, 없으면 +V (탄젠트 프레임의 B).
// 머리카락 카드는 보통 가닥이 V 를 따라 놓임
// (Celeste 머리카락도 V — +U 로 두면 하이라이트가 가닥을 따라 세로로 늘어짐).
// 셰이딩 노멀에 직교화. 탄젠트 프레임은 EvaluateMaterialSurface 와 같은 식.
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
    h.shift = hairShift;
    h.model = hairModel;
    h.scatter = hairScatter;
    return h;
}
#endif // SHERLOCK_HAIR_LIGHTING_ONLY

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

// ---- Marschner (재질 hairModel = 1, docs/features/character-materials/character-materials-stage5-plan.html 3.5) ----
// Karis 2016, "Physically Based Hair Shading in Unreal" (SIGGRAPH PBS 코스 슬라이드) 의 근사.
// u = 가닥 방향, ωi = L, ωr = V.
//     sinθi = L·u, sinθr = V·u, θd = (θr − θi) / 2, φ = 가닥에 수직인 평면에 투영한 L·V 사이 각
//     S = Σ_p M_p · N_p   (p = R, TT, TRT)
//     M_p = 가우시안 g(β_p; sinθi + sinθr − α_p)   (d'Eon 2011 의 에너지 보존 식 대신, 슬라이드 그대로)
//     N_R   = ¼ cos(φ/2) · F(η, √(½ + ½ ωi·ωr))
//     N_TT  = (1 − f)² · C^(√(1 − h²a²) / (2 cosθd)) · e^(−3.65 cosφ − 3.98),
//             h = (1 + a(0.6 − 0.8 cosφ)) cos(φ/2), a = 1/η',
//             η' ≈ 1.19 / cosθd + 0.36 cosθd, f = F(η, cosθd √(1 − h²))
//     N_TRT = (1 − f)² f · C^(0.8 / cosθd) · e^(17 cosφ − 16.78),
//             h = √3/2 → f = F(η, cosθd / 2)
//     F = Schlick, η = 1.55 (사람 머리카락), C = 기본색 (흡수를 색으로 고름)
// 슬라이드에 값이 없는 것:
//   비늘 기울기 α 와 폭 β 의 엽별 비율은 Marschner 2003 의 관계를 씀
//     (α_TT = −α_R/2, α_TRT = −3α_R/2, β_TT = β_R/2, β_TRT = 2β_R).
//   α_R = −6° (논문 범위 −10° ~ −5°).
//   β_R = 거칠기² 이며 0.02 아래로 내리지 않음 — 가우시안이 뾰족해져 한 픽셀짜리 반짝임이 남.
//   R 엽의 Weta 방위각 보정은 슬라이드에 식이 없어 넣지 않음.
// 다중 산란 (슬라이드의 마지막 근사):
//   V 를 가닥에 수직으로 투영한 방향을 가짜 노멀 n 으로 두고 √C (n·L + 1) / (4π) 를 씀.
//   재질 hairScatter 를 곱함 — 같은 기본색이면 이 항이 밝기의 대부분이라
//     Kajiya-Kay 보다 밝고 회색으로 보이므로, 밝기를 낮추는 손잡이임 (1 = 근사 그대로).
//   슬라이드의 (C / 휘도)^(1 − 그림자) 는 그림자 맵 값을 머리 다발 속 경로 길이로 쓰는 항인데,
//     이 엔진의 그림자는 머리·몸에 가려진 것도 같은 값이라 가려진 빛이 색만 바뀌어 새어 나옴 —
//     빼고 그림자를 그대로 곱함.
// 엔진 관례 (확산 = albedo, BRDF × π) 에 맞춰 S 에 π 를 곱하고,
// 빛 쪽 코사인은 cosθi (가닥에 수직인 성분) 를 곱함.
// 투과 세기 (텍스처 × hairTransmission) 는 TT 엽에 곱함 — Kajiya-Kay 의 투과 근사와 같은 손잡이.
static const float kHairEta = 1.55f;
static const float kHairCuticleTilt = 0.10472f;   // α_R = −6° (라디안) 의 크기

float HairFresnel(float cosTheta)
{
    const float f0 = ((1.0f - kHairEta) / (1.0f + kHairEta)) * ((1.0f - kHairEta) / (1.0f + kHairEta));
    const float x = 1.0f - saturate(cosTheta);
    return f0 + (1.0f - f0) * x * x * x * x * x;
}

float HairGaussian(float beta, float x)
{
    return exp(-0.5f * x * x / (beta * beta)) / (beta * 2.5066283f);   // √(2π)
}

// 빛 하나의 S · cosθi · π (그림자·빛 세기 제외). color = 기본색, transmission = TT 배율.
float3 HairMarschner(float3 L, float3 V, float3 u, float3 color, float roughness, float transmission)
{
    const float sinThetaI = clamp(dot(L, u), -1.0f, 1.0f);
    const float sinThetaR = clamp(dot(V, u), -1.0f, 1.0f);
    const float cosThetaD = max(cos(0.5f * abs(asin(sinThetaR) - asin(sinThetaI))), 1.0e-3f);
    const float3 Lp = L - sinThetaI * u;
    const float3 Vp = V - sinThetaR * u;
    const float cosPhi = dot(Lp, Vp) * rsqrt(dot(Lp, Lp) * dot(Vp, Vp) + 1.0e-4f);
    const float cosHalfPhi = sqrt(saturate(0.5f + 0.5f * cosPhi));
    const float sumSin = sinThetaI + sinThetaR;

    const float betaR = max(roughness * roughness, 0.02f);
    const float alphaR = -kHairCuticleTilt;

    // R
    const float mR = HairGaussian(betaR, sumSin - alphaR);
    const float nR = 0.25f * cosHalfPhi * HairFresnel(sqrt(saturate(0.5f + 0.5f * dot(L, V))));

    // TT
    const float mTT = HairGaussian(betaR * 0.5f, sumSin + alphaR * 0.5f);
    const float etaPrime = 1.19f / cosThetaD + 0.36f * cosThetaD;
    const float a = 1.0f / etaPrime;
    const float hTT = (1.0f + a * (0.6f - 0.8f * cosPhi)) * cosHalfPhi;
    const float fTT = HairFresnel(cosThetaD * sqrt(saturate(1.0f - hTT * hTT)));
    const float3 tTT = pow(max(color, 1.0e-4f), sqrt(saturate(1.0f - hTT * hTT * a * a)) / (2.0f * cosThetaD));
    const float3 nTT = (1.0f - fTT) * (1.0f - fTT) * tTT * exp(-3.65f * cosPhi - 3.98f);

    // TRT
    const float mTRT = HairGaussian(betaR * 2.0f, sumSin + alphaR * 1.5f);
    const float fTRT = HairFresnel(cosThetaD * 0.5f);
    const float3 tTRT = pow(max(color, 1.0e-4f), 0.8f / cosThetaD);
    const float3 nTRT = (1.0f - fTRT) * (1.0f - fTRT) * fTRT * tTRT * exp(17.0f * cosPhi - 16.78f);

    const float cosThetaI = sqrt(saturate(1.0f - sinThetaI * sinThetaI));
    return (mR * nR + mTT * nTT * transmission + mTRT * nTRT) * (cosThetaI * PI);
}

// 다중 산란 근사 × π (위 머리말). 가짜 노멀은 V 를 가닥에 수직으로 투영한 방향.
float3 HairMultipleScattering(float3 L, float3 V, float3 u, float3 color)
{
    const float3 n = SafeNormalize(V - u * dot(u, V), V);
    return sqrt(max(color, 0.0f)) * ((dot(n, L) + 1.0f) * 0.25f);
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
        [branch]
        if (h.model > 0.5f)
        {
            const float3 strand = HairMarschner(surfaceToLight, viewDirection, h.tangent, s.albedo, s.roughness, h.transmission) +
                                  HairMultipleScattering(surfaceToLight, viewDirection, h.tangent, s.albedo) * h.scatter;
            result = strand * radiance;
        }
        else
        {
            const float wrap = saturate(dot(s.normal, surfaceToLight) * 0.75f + 0.25f);
            const float3 halfVector = SafeNormalize(surfaceToLight + viewDirection, s.normal);
            const float n1 = HairExponent(s.roughness);
            const float n2 = max(n1 * 0.25f, 1.0f);
            const float3 T1 = SafeNormalize(h.tangent + h.shift.x * s.normal, h.tangent);
            const float3 T2 = SafeNormalize(h.tangent + h.shift.y * s.normal, h.tangent);
            const float3 primary = s.F0 * (0.2f * sqrt(n1 + 2.0f) * HairStrandSpecular(T1, halfVector, n1));
            const float3 secondary = s.albedo * (0.2f * sqrt(n2 + 2.0f) * HairStrandSpecular(T2, halfVector, n2));
            const float3 diffuse = s.albedo * (1.0f - s.metallic);
            const float back = saturate(dot(-surfaceToLight, viewDirection));
            const float3 transmitted = h.transmission * sqrt(s.albedo) * pow(back, 6.0f);
            result = ((diffuse + primary + secondary) * wrap + transmitted) * radiance;
        }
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
