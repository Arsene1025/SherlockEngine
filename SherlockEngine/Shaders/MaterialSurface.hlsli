// 재질 셋(Material.hlsli)과 메시 보간값(Mesh.hlsli 의 VSOutput)에서 SurfaceData 를 만듦.
// 포워드 BasicPS 와 G-buffer PS 가 같이 씀 — 두 경로가 재질을 똑같이 읽어야 디퍼드 화면이 포워드와 같아짐.
//
// 세 단계로 나뉨:
//   MaterialParallaxUV       패럴랙스로 민 UV. PS 가 맨 앞에서 input.uv 를 이 값으로 바꿈 → 아래 두 함수와 디졸브 노이즈가 모두 밀린 UV 를 읽음
//   MaterialBaseColor        기본색·알파 (텍스처 × 정점 색 × baseColor). 알파 컷아웃과 unlit 판정이 이 값만 씀
//   EvaluateMaterialSurface  나머지 PBR 입력과 노멀 (노말맵·뒷면 뒤집기·클리어코트 노멀), 오브젝트별 강조·디졸브 경계 빛 (b1)
// 디졸브의 clip 은 PS 가 컷아웃 clip 바로 뒤에서 직접 부름 (DissolveClip) — 이 파일은 경계 빛만 발광에 더함.
#ifndef SHERLOCK_MATERIAL_SURFACE_HLSLI
#define SHERLOCK_MATERIAL_SURFACE_HLSLI

#include "Mesh.hlsli"
#include "Material.hlsli"
#include "Shading.hlsli"
#include "Dissolve.hlsli"

// 패럴랙스 (offset limiting, Welsh 2004 — docs/features/character-materials/character-materials-plan.html 3.7). 높이 맵을 원래 UV 로 읽고, 탄젠트 공간 시선 방향의
// xy 를 (높이 − 기준면) × 배율만큼 곱해 UV 에 더함. V_ts.z 로 나누지 않아 스치는 각도에서도 오프셋이 배율을 넘지 않음.
// 탄젠트 프레임은 EvaluateMaterialSurface 와 같은 식 (B 가 +v 방향 — 노멀 맵과 같은 규칙). parallaxScale 이 0 이면 UV 를 그대로 돌려줌
// (상수 분기라 이전과 비트 단위로 같음). 높이 표본은 분기 밖에서 항상 읽음 (그래디언트는 균일한 흐름에서만 안전).
// 시차 차폐 매핑 (POM, Tatarchuk 2006 — docs/features/character-materials/character-materials-stage5-plan.html 3.4). 시선 광선을 높이 1 에서 0 까지 같은 간격으로
// 내려가며 처음 높이 맵 아래로 들어간 단계를 찾고, 앞 단계와 사이를 직선으로 보정함. 기하 표면은 높이 parallaxRefPlane 에 있다고 봄 —
// 높이 h 의 광선 점은 uv0 + (V.xy / V.z) × parallaxScale × (h − 기준면). 오프셋 한 번 (아래 MaterialParallaxUV) 과 같은 기준면·부호.
// 표본은 SampleGrad (원래 UV 의 기울기): 반복문 안 Sample 은 기울기가 정의되지 않고, 밀린 UV 의 기울기는 홈 경계에서 튐.
float2 ParallaxOcclusionUV(float2 uv0, float3 viewTangent)
{
    const float2 dx = ddx(uv0);
    const float2 dy = ddy(uv0);
    // 스치듯 볼수록 V.z → 0 이라 이동이 끝없이 커짐 — 0.1 아래로 내리지 않음
    const float2 slope = viewTangent.xy / max(viewTangent.z, 0.1f) * parallaxScale;
    // 비스듬할수록 단계를 늘림: 정면 (|V.z| = 1) 은 최대의 1/4
    const float count = max(round(lerp(parallaxSteps, parallaxSteps * 0.25f, saturate(abs(viewTangent.z)))), 1.0f);
    const float layer = 1.0f / count;
    float rayHeight = 1.0f;
    float surface = heightTexture.SampleGrad(albedoSampler, uv0 + slope * (rayHeight - parallaxRefPlane), dx, dy).r;
    float prevRay = rayHeight;
    float prevSurface = surface;
    [loop]
    for (uint i = 0; i < (uint)count && surface < rayHeight; ++i)
    {
        prevRay = rayHeight;
        prevSurface = surface;
        rayHeight -= layer;
        surface = heightTexture.SampleGrad(albedoSampler, uv0 + slope * (rayHeight - parallaxRefPlane), dx, dy).r;
    }
    // 앞 단계는 광선이 표면 위 (above ≥ 0), 이번 단계는 아래 (below ≤ 0). 둘 사이 (광선 − 표면) 가 0 이 되는 높이.
    // 첫 표본부터 닿았으면 (above = below = 0) 높이 1 그대로.
    const float above = prevRay - prevSurface;
    const float below = rayHeight - surface;
    const float t = above / max(above - below, 1e-5f);
    return uv0 + slope * (lerp(prevRay, rayHeight, t) - parallaxRefPlane);
}

float2 MaterialParallaxUV(VSOutput input, bool isFrontFace)
{
    // 높이 읽기도 분기 안 — 패럴랙스 없는 재질 (대부분) 은 높이 텍스처를 읽지 않음. parallaxScale 은 재질 상수라 균일한 분기.
    // 반환문은 하나 — 중간 return 이 있으면 fxc 가 X4000 (초기화 안 된 변수) 경고를 냄.
    float2 uv = input.uv;
    [branch]
    if (parallaxScale != 0.0f)
    {
        const float faceSign = isFrontFace ? 1.0f : -1.0f;
        const float3 N = faceSign * SafeNormalize(input.normal, float3(0.0f, 1.0f, 0.0f));
        const float3 T = SafeNormalize(input.tangent.xyz - N * dot(N, input.tangent.xyz), float3(1.0f, 0.0f, 0.0f));
        const float3 B = cross(N, T) * input.tangent.w;
        const float3 V = SafeNormalize(cameraPosition - input.worldPosition, N);
        const float2 viewTangent = float2(dot(V, T), dot(V, B));
        [branch]
        if (parallaxSteps >= 1.0f)
        {
            uv = ParallaxOcclusionUV(input.uv, float3(viewTangent, dot(V, N)));
        }
        else
        {
            // 오프셋 한 번 (오프셋 제한, V.z 로 나누지 않음)
            const float height = heightTexture.Sample(albedoSampler, input.uv).r;
            uv = input.uv + viewTangent * ((height - parallaxRefPlane) * parallaxScale);
        }
    }
    return uv;
}

// 캐릭터 재질 G-buffer 칸 (GB4, GBuffer.hlsli): r = 셰이딩 모델 ÷ 255, g = 피부 SSS 세기 (피부가 아니면 0),
// b = 피부 투과 세기 ÷ 4 (마스크 R × skinTransmission, docs/features/character-materials/character-materials-stage5-plan.html 3.2). 포워드 디버그 뷰 19 도 같은 값을 씀.
float4 MaterialCharacterData(float2 uv)
{
    const bool skin = shadingModel == SHADING_MODEL_SKIN;
    const float mask = subsurfaceTexture.Sample(albedoSampler, uv).r;
    const float sss = saturate(mask * subsurfaceStrength);
    const float transmission = saturate(mask * skinTransmission * 0.25f);
    return float4(shadingModel / 255.0f, skin ? sss : 0.0f, skin ? transmission : 0.0f, 0.0f);
}

// Reoriented Normal Mapping (Barré-Brisebois·Hill 2012, "Blending in Detail"). 두 탄젠트 공간 노멀 (단위 벡터) 에서 디테일을 기본 노멀이
// 가리키는 방향으로 돌려 얹음. base = (0,0,1) 이면 detail 그대로, detail = (0,0,1) 이면 base 그대로.
float3 BlendNormalsRnm(float3 base, float3 detail)
{
    const float3 t = base + float3(0.0f, 0.0f, 1.0f);
    const float3 u = detail * float3(-1.0f, -1.0f, 1.0f);
    return t * dot(t, u) / t.z - u;
}

// 재질의 기본색 × 정점 색 × 텍스처. sRGB 텍스처는 샘플링할 때 하드웨어가 선형으로 변환해 주므로
// 여기서부터 모든 색은 선형 공간임.
float4 MaterialBaseColor(VSOutput input)
{
    const float4 texel = albedoTexture.Sample(albedoSampler, input.uv);
    return input.col * baseColor * texel;
}

// 오브젝트별 강조 (b1 PerObject 의 highlight*, C++ Scene/Highlight.h). 강조가 없는 오브젝트는 값이 모두 0 이라 lerp(…, 0) 과
// + 0 이 되어 결과가 강조 이전과 같음. 포워드의 unlit 경로(BasicPixelShader.hlsl)도 같은 두 함수를 씀.
// 기본색 섞기: F0 를 만들기 전에 섞어야 금속도 색이 바뀜 (금속은 확산이 없고 F0 = 기본색).
float3 HighlightAlbedo(float3 albedo)
{
    return lerp(albedo, highlightTint.rgb, saturate(highlightTint.a));
}

// 발광에 더할 값: 번쩍임 + 가장자리 빛. 가장자리 빛은 기하 노멀(노말맵 전)로 계산함 — 실루엣을 따라야 하고, 노말맵의 잔무늬가
// 반짝이지 않게. 시선 방향은 포워드 조명과 같은 식 (카메라 위치 − 픽셀 위치). 지수는 C++ 가 0.1 이상으로 넘기지만 여기서도 자름
// (0 지수의 pow(0, 0) 이 NaN 이 되지 않게).
float3 HighlightEmission(float3 geometricNormal, float3 worldPosition)
{
    const float3 viewDirection = SafeNormalize(cameraPosition - worldPosition, float3(0.0f, 0.0f, -1.0f));
    const float rim = pow(saturate(1.0f - saturate(dot(geometricNormal, viewDirection))), max(highlightRim.a, 0.1f));
    return highlightFlash.rgb + highlightRim.rgb * rim;
}

#ifndef RAIN_NO_WETNESS
// 젖음 (Lagarde, "Water drop 2a — Dynamic rain and its effects"). 다공성 면은 물이 스며 확산이 어두워지고, 표면에 얇은 물막이 생겨
// 거칠기가 내려감. 금속은 스며들지 않으므로 어두워지지 않음. 웅덩이는 물이 표면을 덮은 것 — 아주 매끈한 유전체 (물 F0 ≈ 0.02).
// SurfaceData 가 다 채워지기 전에 부르므로 (F0 전) 칸을 따로 받음. wet = puddle = 0 이면 그대로.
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

// 스페큘러 AA (Tokuyoshi·Kaplanyan 2019 "Improved Geometric Specular Antialiasing", docs/features/taa-adaptive/taa-flicker-detection-plan.html 12장).
// 픽셀 안에서 노멀이 바뀌는 만큼(화면 미분) 하이라이트 로브를 넓힘: α² += min(2σ²(|∂n/∂x|² + |∂n/∂y|²), κ). du·dv 는 호출하는 쪽이 균일한 흐름에서 구함.
float SpecularAntiAliasing(float roughness, float3 du, float3 dv, float scale)
{
    const float kernel = min(2.0f * shadowExtra.y * (dot(du, du) + dot(dv, dv)), shadowExtra.z) * scale;
    const float a = roughness * roughness;   // GGX α
    return sqrt(sqrt(saturate(a * a + kernel)));
}

// baseColorAlpha = MaterialBaseColor 의 결과. isFrontFace = SV_IsFrontFace (양면 재질의 뒷면 노멀을 뒤집음).
SurfaceData EvaluateMaterialSurface(VSOutput input, bool isFrontFace, float4 baseColorAlpha)
{
    SurfaceData s;
    s.albedo = HighlightAlbedo(baseColorAlpha.rgb);
    s.alpha = baseColorAlpha.a;

    // PBR 입력. 텍스처가 없으면 흰색이라 계수가 그대로 쓰임. 거칠기 하한은 GGX 의 0 나눗셈과 점광원의 바늘
    // 같은 하이라이트를 막음.
    const float4 metalRough = metallicRoughnessTexture.Sample(albedoSampler, input.uv);
    s.metallic = saturate(metallic * metalRough.b);
    s.roughness = clamp(roughness * metalRough.g, 0.03f, 1.0f);
    s.ao = lerp(1.0f, occlusionTexture.Sample(albedoSampler, input.uv).r, occlusionStrength);
#ifndef RAIN_NO_WETNESS
    // 비 (Rain.hlsli): 비를 맞는 면은 어두워지고 매끈해짐, 위를 보는 면에는 웅덩이. F0 를 만들기 전에 바꿔야 금속의 F0 도 따라감.
    // 비가 없으면 (rainParams.y = 0) wet = puddle = 0 이라 아무것도 바뀌지 않음.
    const float3 rainNormal = (isFrontFace ? 1.0f : -1.0f) * SafeNormalize(input.normal, float3(0.0f, 1.0f, 0.0f));
    const float rainWet = RainWetAmount(input.worldPosition, rainNormal);
    // 컷아웃 재질 (잎·철망) 에는 물이 고이지 않음. 디버그 뷰 18 의 B 는 재질을 모르므로 이런 면에도 웅덩이 자리를 보여 줌.
    const float rainPuddle = alphaCutoff > 0.0f ? 0.0f : RainPuddle(input.worldPosition, rainNormal.y, rainWet);
    ApplyWetness(s.albedo, s.metallic, s.roughness, rainWet, rainPuddle);
#endif
    s.emission = emissive * emissiveTexture.Sample(albedoSampler, input.uv).rgb;
    // F0: 수직으로 볼 때의 반사율. 유전체는 굴절률에서 나온 값(ior 1.5 → 4%)에 반사 색·세기를 곱한 것, 금속은
    // 자기 색. F90: 스치는 각도의 반사율 — 유전체는 specularFactor, 금속은 1. 금속은 확산이 없음(kd 의 1 − metallic).
    // KHR_materials_specular 기본값(factor 1, 흰색)이면 F0 = 0.04, F90 = 1 로 이전과 같음. three.js 와 같은 식.
    const float specularWeight = saturate(specularFactor * specularTexture.Sample(albedoSampler, input.uv).a);
    const float3 specularTint = specularColor * specularColorTexture.Sample(albedoSampler, input.uv).rgb;
    const float iorRatio = (max(ior, 1.0f) - 1.0f) / (max(ior, 1.0f) + 1.0f);
    const float3 dielectricF0 = min(iorRatio * iorRatio * specularTint, 1.0f) * specularWeight;
    s.F0 = lerp(dielectricF0, s.albedo, s.metallic);
    s.F90 = lerp(specularWeight, 1.0f, s.metallic);

    // 노멀 매핑. 탄젠트 공간(T, B, N) 의 노멀 맵 값을 월드 공간으로 변환함.
    // 노멀 맵은 선형 텍스처이고 (0.5, 0.5, 1) 이 "평평"을 뜻함. B 는 정점 탄젠트의 손잡이(w)로 복원함.
    // 양면 재질(doubleSided)의 뒷면: 정점 노멀은 앞면 쪽을 향하므로, 카메라 쪽을 보도록 뒤집음. 단면 재질은 뒷면이
    // 컬링되어 항상 앞면이라 아무 일도 없음. 탄젠트 B 는 아래에서 뒤집힌 노멀로 다시 만들어지므로 함께 따라 뒤집힘.
    const float faceSign = isFrontFace ? 1.0f : -1.0f;
    s.geometricNormal = faceSign * SafeNormalize(input.normal, float3(0.0f, 1.0f, 0.0f));
    const float3 T = SafeNormalize(input.tangent.xyz - s.geometricNormal * dot(s.geometricNormal, input.tangent.xyz), float3(1.0f, 0.0f, 0.0f));
    const float3 B = cross(s.geometricNormal, T) * input.tangent.w;
    float3 tangentNormal = normalTexture.Sample(albedoSampler, input.uv).xyz * 2.0f - 1.0f;
    tangentNormal.xy *= normalStrength;
    // 디테일 노멀 (얼굴 모공). 디테일 UV = UV × detailUvScale, 디테일 xy 에 세기 × 마스크를 곱함. 두 노멀을 단위 벡터로 맞춘 뒤 RNM 으로 얹음.
    // 세기 0 이면 위의 값을 그대로 씀 (상수 분기 — 이전과 비트 단위로 같음). 표본은 분기 밖에서 항상 읽음.
    float3 detailNormal = detailNormalTexture.Sample(albedoSampler, input.uv * detailUvScale).xyz * 2.0f - 1.0f;
    detailNormal.xy *= detailNormalStrength * detailMaskTexture.Sample(albedoSampler, input.uv).r;
    const float3 blendedNormal = BlendNormalsRnm(SafeNormalize(tangentNormal, float3(0.0f, 0.0f, 1.0f)), SafeNormalize(detailNormal, float3(0.0f, 0.0f, 1.0f)));
    tangentNormal = detailNormalStrength > 0.0f ? blendedNormal : tangentNormal;
    s.normal = SafeNormalize(tangentNormal.x * T + tangentNormal.y * B + tangentNormal.z * s.geometricNormal, s.geometricNormal);
    // 스페큘러 AA 의 노멀 미분: 젖음 물결을 얹기 전 노멀 (물결은 시간에 따라 움직이는 무늬라 거칠기로 뭉개지 않음). 함수 최상위에서 구함
    const float3 normalDdx = ddx(s.normal);
    const float3 normalDdy = ddy(s.normal);
#ifndef RAIN_NO_WETNESS
    // 웅덩이는 물이 표면 요철을 덮어 평평 (기하 노멀 쪽으로), 젖은 위쪽 면에는 빗방울 물결.
    s.normal = ApplyWetNormal(s.normal, s.geometricNormal, input.worldPosition, rainWet, rainPuddle);
#endif

    // 클리어코트 (KHR_materials_clearcoat). 텍스처가 없으면 흰색이라 계수가 그대로 쓰임. 코팅 노멀 맵이 없으면 평평한
    // 노멀이 꽂혀 기하 노멀과 같아짐 — 코팅은 기본 층의 노멀 맵을 따르지 않는다는 glTF 규칙. 분기 안에서 샘플하지 않고
    // 항상 샘플함 (그래디언트 계산이 균일한 흐름에서만 안전하므로).
    s.clearcoat = saturate(clearcoatFactor * clearcoatTexture.Sample(albedoSampler, input.uv).r);
    s.clearcoatRoughness = clamp(clearcoatRoughness * clearcoatRoughnessTexture.Sample(albedoSampler, input.uv).g, 0.03f, 1.0f);
    float3 coatTangentNormal = clearcoatNormalTexture.Sample(albedoSampler, input.uv).xyz * 2.0f - 1.0f;
    coatTangentNormal.xy *= clearcoatNormalScale;
    s.clearcoatNormal = SafeNormalize(coatTangentNormal.x * T + coatTangentNormal.y * B + coatTangentNormal.z * s.geometricNormal, s.geometricNormal);
    const float3 coatDdx = ddx(s.clearcoatNormal);
    const float3 coatDdy = ddy(s.clearcoatNormal);
    if (shadowExtra.y > 0.0f)   // 끄면 거칠기를 건드리지 않음 (상수 분기 — 예전과 같은 값)
    {
#ifndef RAIN_NO_WETNESS
        const float puddleScale = 1.0f - rainPuddle;   // 웅덩이는 평평한 물 (노멀이 기하 노멀 쪽으로 감)
#else
        const float puddleScale = 1.0f;
#endif
        s.roughness = SpecularAntiAliasing(s.roughness, normalDdx, normalDdy, puddleScale);
        s.clearcoatRoughness = SpecularAntiAliasing(s.clearcoatRoughness, coatDdx, coatDdy, 1.0f);
    }

    // 투과 (KHR_materials_transmission): 비금속의 확산을 transmission 만큼 줄이고, 블렌딩 재질은 그만큼 뒤가 비치게
    // 알파를 낮춤 (BasicPS 끝). 반사(스페큘러)는 줄이지 않음. 굴절·틴트는 없음 — 뒤의 색이 그대로 비침.
    s.transmission = saturate(transmissionFactor * transmissionTexture.Sample(albedoSampler, input.uv).r) * (1.0f - s.metallic);

    // 오브젝트별 강조의 발광 몫과 디졸브 경계 빛. 포워드는 조명 결과에, 디퍼드는 G-buffer 의 발광 칸(view.hdr)에 그대로 실림.
    s.emission += HighlightEmission(s.geometricNormal, input.worldPosition) + DissolveEdgeEmission(DissolveNoise(input.uv));
    return s;
}

#endif // SHERLOCK_MATERIAL_SURFACE_HLSLI
