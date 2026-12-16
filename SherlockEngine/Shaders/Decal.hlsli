// 디퍼드 데칼 (docs/features/decal/decal-plan.html, Graphics/RendererDecal.cpp).
// G-buffer 패스 바로 뒤에 데칼마다 상자를 그려 상자 안 불투명 표면의 G-buffer 를 바꿈.
//
// 셋 (Graphics/ShaderConstants.h 의 데칼 절):
//   0 프레임 셋     b0 (카메라·비), t24·t43 (젖음) — 다른 패스와 같은 셋
//   1 데칼 장면 셋  t23 깊이, t26 GB1 (zw = 기하 노멀), t32 GB4 (r = 셰이딩 모델), t33 거칠기 — 뷰마다.
//                   노멀·거칠기 데칼이 보이는 뷰는 복사본 셋: t26 = GB1 복사본, t33 = GB2.a 복사본
//                   (그 패스에서 GB1·GB2 는 렌더 타깃).
//                   아니면 t26 = GB1 이고 t33 은 흰색 (읽지 않음)
//   2 데칼 셋       b3 Decal, t0 기본색, t1 노멀, t2 금속성-거칠기, s0 — 데칼마다
//
// 상자 = 데칼 단위 정육면체 (−0.5 … 0.5) 를 decalToWorld 로 편 것. 투영은 데칼 −Y, UV = (local.x + 0.5, 0.5 − local.z).
// 뒷면만 그리고 (앞면 컬링) 깊이 GreaterEqual — 카메라가 상자 안에 들어가도 데칼이 사라지지 않음 (계획 3.7).
#ifndef SHERLOCK_DECAL_HLSLI
#define SHERLOCK_DECAL_HLSLI

#include "Wetness.hlsli"   // Rain.hlsli → Common.hlsli (b0). 데칼 값도 재질과 같은 식으로 적심 (계획 3.5)

cbuffer Decal : register(b3)
{
    matrix worldToDecal;          // 월드 → 데칼 단위 정육면체
    // xyz = 축 X·Y·Z × 상자 길이, 중심 (VS). w = edgeFade, cos(시작각), cos(끝각), 텍셀 하나의 월드 크기 (m)
    float4 decalToWorld[4];
    float4 decalColor;            // rgb = 기본색 배율 (선형), a = 불투명도
    float4 decalSurface;          // x = 금속성, y = 거칠기, z = 노멀 배율, w = 노멀·거칠기 드로우 플래그 (1 = 노멀, 2 = 거칠기, 합)
    float4 decalUvTransform;      // xy = 반복, zw = 이동
    float4 decalLodOffset;        // x = 노멀 텍스처 밉 보정, y = 금속성-거칠기 텍스처 밉 보정
};

Texture2D decalBaseColorTexture : register(t0);           // sRGB, a = 불투명도 마스크
Texture2D decalNormalTexture : register(t1);              // 탄젠트 공간 노멀 (3단계)
Texture2D decalMetallicRoughnessTexture : register(t2);   // G = 거칠기, B = 금속성
SamplerState decalSampler : register(s0);                 // 반복이 없으면 Clamp, 있으면 Wrap (RendererDecal.cpp)

Texture2D<float> decalSceneDepth : register(t23);
Texture2D<float4> decalSceneGBuffer1 : register(t26);
Texture2D<float4> decalSceneGBuffer4 : register(t32);
Texture2D<float> decalSceneRoughness : register(t33);   // GB2.a 복사본 (노멀·거칠기 드로우만 읽음)

// 상자 정점 36 개 (삼각형 12 개). 꼭짓점 번호의 비트 0·1·2 = x·y·z 가 +0.5.
// 각 삼각형은 바깥에서 볼 때 시계 방향 (= 앞면, frontCounterClockwise = false) 이라
// 앞면 컬링을 켜면 안쪽 면만 남음.
static const uint kDecalBoxIndices[36] = {
    4, 6, 2, 4, 2, 0,   // −X
    1, 3, 7, 1, 7, 5,   // +X
    1, 5, 4, 1, 4, 0,   // −Y
    2, 6, 7, 2, 7, 3,   // +Y
    2, 3, 1, 2, 1, 0,   // −Z
    4, 5, 7, 4, 7, 6,   // +Z
};

float3 DecalBoxCorner(uint vertexId)
{
    const uint corner = kDecalBoxIndices[vertexId];
    const float3 local = float3((corner & 1u) ? 0.5f : -0.5f, (corner & 2u) ? 0.5f : -0.5f, (corner & 4u) ? 0.5f : -0.5f);
    return decalToWorld[3].xyz + local.x * decalToWorld[0].xyz + local.y * decalToWorld[1].xyz + local.z * decalToWorld[2].xyz;
}

// 데칼이 닿은 G-buffer 픽셀 하나. 상자 밖·캐릭터 픽셀이면 valid = false.
struct DecalPixel
{
    bool valid;
    float3 worldPosition;
    float3 geometricNormal;
    float3 local;    // 데칼 단위 정육면체 좌표
    float2 uv;
    float weight;    // 각도 페이드 × 끝 페이드 (텍스처 알파·불투명도는 아직 곱하지 않음)
    float lod;       // 기본색 텍스처 밉 (해석적, 계획 3.6)
};

DecalPixel LoadDecalPixel(float4 svPosition)
{
    DecalPixel d;
    d.valid = false;
    d.weight = 0.0f;
    d.lod = 0.0f;
    d.uv = float2(0.0f, 0.0f);
    d.geometricNormal = float3(0.0f, 1.0f, 0.0f);
    const int2 pixel = int2(svPosition.xy);
    const float depth = decalSceneDepth.Load(int3(pixel, 0));
    d.worldPosition = ReconstructWorldPosition(svPosition.xy, depth);
    d.local = mul(float4(d.worldPosition, 1.0f), worldToDecal).xyz;
    // 피부·머리카락 (GB4 셰이딩 모델 ≠ 0) 은 받지 않음 —
    // 캐릭터를 지나가는 바닥 데칼이 피부에 묻지 않게 (계획 4.1).
    // 스키닝 메시 전체 (옷 포함) 는 4단계의 스텐실 비트가 PSO 에서 거름 —
    // 이 검사는 스키닝이 아닌 피부·머리카락 메시 몫으로 남김.
    // 상자 밖 (깊이 테스트는 뒷면 앞의 표면을 모두 통과시킴) 도 버림.
    const bool character = decalSceneGBuffer4.Load(int3(pixel, 0)).r > 0.5f / 255.0f;
    if (!character && all(abs(d.local) <= 0.5f))
    {
        d.geometricNormal = DecodeOct(decalSceneGBuffer1.Load(int3(pixel, 0)).zw);
        // 각도 페이드 (계획 3.4): 기하 노멀과 데칼 위쪽 축의 cos.
        // 시작각보다 작으면 1, 끝각보다 크면 0 — 벽·뒷면에 늘어난 줄무늬를 막음
        const float3 axisY = normalize(decalToWorld[1].xyz);
        const float c = dot(d.geometricNormal, axisY);
        const float angleWeight = saturate((c - decalToWorld[2].w) / max(decalToWorld[1].w - decalToWorld[2].w, 1e-4f));
        // 끝 페이드: 투영 깊이 (local.y) 의 위아래 edgeFade 만큼에서 사라짐
        const float edgeFade = decalToWorld[0].w;
        const float edgeWeight = edgeFade > 0.0f ? saturate((0.5f - abs(d.local.y)) / edgeFade) : 1.0f;
        d.weight = angleWeight * edgeWeight;
        d.uv = float2(d.local.x + 0.5f, 0.5f - d.local.z) * decalUvTransform.xy + decalUvTransform.zw;

        // 해석적 밉 (계획 3.6): 화면 미분은 물체 윤곽에서 옆 픽셀이 먼 배경이라
        // 가장 작은 밉을 골라 1 px 테두리가 깜빡임.
        // 픽셀 하나의 월드 크기 w = 2 · (원근이면 뷰 깊이, 직교면 1) / (proj[1][1] · 화면 높이).
        // 비스듬히 볼수록 한 픽셀이 더 넓게 덮음.
        const bool perspective = proj[2][3] > 0.5f;
        const float viewDepth = ViewDepthFromDevice(depth);
        const float pixelWorld = 2.0f * (perspective ? viewDepth : 1.0f) / (proj[1][1] * screenParams.y);
        const float3 toCamera = SafeNormalize(cameraPosition - d.worldPosition, d.geometricNormal);
        const float texelWorld = decalToWorld[3].w;
        d.lod = texelWorld > 0.0f ? log2(max(pixelWorld / (texelWorld * max(abs(dot(d.geometricNormal, toCamera)), 0.1f)), 1e-6f)) : 0.0f;
        d.valid = true;
    }
    return d;
}

// 데칼의 색 묶음 (젖음까지 입힌 알베도·금속성·거칠기와 불투명도). 계획 3.3·3.5.
struct DecalSurfaceValues
{
    float3 albedo;
    float metallic;
    float roughness;
    float alpha;
};

DecalSurfaceValues EvaluateDecalSurface(DecalPixel d)
{
    DecalSurfaceValues v;
    const float4 base = decalBaseColorTexture.SampleLevel(decalSampler, d.uv, d.lod) * decalColor;
    const float4 metalRough = decalMetallicRoughnessTexture.SampleLevel(decalSampler, d.uv, d.lod + decalLodOffset.y);
    v.albedo = base.rgb;
    v.alpha = saturate(base.a * d.weight);
    v.metallic = saturate(decalSurface.x * metalRough.b);
    v.roughness = clamp(decalSurface.y * metalRough.g, 0.03f, 1.0f);
    // 바탕은 G-buffer 패스에서 이미 젖었음 — 데칼 값도 같은 함수로 적셔야 데칼 자리만 마른 자국이 생기지 않음
    const float wet = RainWetAmount(d.worldPosition, d.geometricNormal);
    const float puddle = RainPuddle(d.worldPosition, d.geometricNormal.y, wet);
    ApplyWetness(v.albedo, v.metallic, v.roughness, wet, puddle);
    return v;
}

#endif // SHERLOCK_DECAL_HLSLI
