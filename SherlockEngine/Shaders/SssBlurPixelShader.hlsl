// 피부 SSS 분리형 블러 (Jimenez 등 2015 "Separable Subsurface Scattering").
// (docs/features/character-materials/character-materials-plan.html 3.5·4.7)
// 풀스크린 (ScreenVS).
//   가로 패스:  sssDiffuse (t13) → sssTemp 에 덮어쓰기.
//   세로 패스:  sssTemp (t13) → 블러 × 알베도 (GB0) 를 hdr 에 가산.
//
// 커널 (C++ RendererSss.cpp UploadSssConstants):
// 피부 확산 프로필 (가우시안 여섯 개의 합, d'Eon·Luebke 2007) 을 1D 로 표본 N 개.
//   sssKernel[i].rgb = 채널별 가중치 (채널마다 합 1), .w = 오프셋 (mm, 가운데 0 이 [0] 번).
// 픽셀 오프셋 = 오프셋(mm) × 0.001 × sssWidth × 이 픽셀의 SSS 세기 (GB4.g) × 1 m 의 화면 픽셀 수.
// 원근은 깊이로 나눔.
// 표본 거르기:
//   피부가 아닌 표본 (GB4 셰이딩 모델 ≠ 1) 은 조도가 0 이므로 가운데 값으로 바꿈 —
//       빛이 배경·눈·머리카락으로 새지 않고, 피부 가장자리가 0 을 섞어 어두워지지도 않음.
//   깊이 차가 큰 표본은 가운데 값 쪽으로 섞음 (follow-surface): t = saturate(|Δz| × sssParams2.y).
// 모든 읽기는 Load (점 표본) — GB4 는 번호라 보간하면 안 되고,
// 조도도 피부 밖은 0 이라 선형 보간이 가장자리를 어둡게 함.
#include "Common.hlsli"

#define MAX_SSS_SAMPLES 25

cbuffer SssParams : register(b4)
{
    float4 sssKernel[MAX_SSS_SAMPLES];
    float4 sssParams;    // xy = 방향 (1,0) 가로 / (0,1) 세로, z = 1 m 당 커널 단위 배율 (0.001 × sssWidth, mm → m), w = 표본 수
    float4 sssParams2;   // x = 1 세로 (마지막) 패스 — 알베도를 곱해 hdr 에 가산, y = follow-surface 배율 (1/m)
};

Texture2D<float4> sssInput : register(t13);
Texture2D<float> sssDepth : register(t23);
Texture2D<float4> sssAlbedo : register(t25);
Texture2D<float4> sssCharacter : register(t32);

bool SssIsSkin(int2 p)
{
    return (uint)round(sssCharacter.Load(int3(p, 0)).r * 255.0f) == 1u;
}

float4 PS_SssBlur(float4 position : SV_POSITION) : SV_TARGET
{
    const int2 pixel = int2(position.xy);
    const float3 center = sssInput.Load(int3(pixel, 0)).rgb;
    const float4 character = sssCharacter.Load(int3(pixel, 0));
    const bool skin = (uint)round(character.r * 255.0f) == 1u;
    const float depth = sssDepth.Load(int3(pixel, 0));

    float3 result = center;
    [branch]
    if (skin && depth < 1.0f && character.g > 0.0f)
    {
        const float viewZ = ViewDepthFromDevice(depth);
        // 1 m 의 화면 픽셀 수: 세로 투영 배율 proj[1][1] × 화면 높이의 반. 원근이면 깊이로 나눔 (proj[2][3] = 1).
        const float pixelsPerMeter = proj[1][1] * screenParams.y * 0.5f / (proj[2][3] > 0.5f ? max(viewZ, 1.0e-3f) : 1.0f);
        const float scale = sssParams.z * character.g * pixelsPerMeter;
        const int2 maxPixel = int2(screenParams.xy) - 1;
        const uint count = (uint)sssParams.w;
        result = center * sssKernel[0].rgb;
        [loop]
        for (uint i = 1; i < count; ++i)
        {
            const float2 offset = sssParams.xy * (sssKernel[i].w * scale);
            const int2 p = clamp(pixel + int2(round(offset)), int2(0, 0), maxPixel);
            float3 sampleColor = sssInput.Load(int3(p, 0)).rgb;
            if (!SssIsSkin(p))
            {
                sampleColor = center;
            }
            const float sampleZ = ViewDepthFromDevice(sssDepth.Load(int3(p, 0)));
            sampleColor = lerp(sampleColor, center, saturate(abs(sampleZ - viewZ) * sssParams2.y));
            result += sampleColor * sssKernel[i].rgb;
        }
    }

    // 세로 패스: 알베도 (GB0, sRGB SRV 라 선형으로 읽힘) 를 곱해 hdr 에 가산
    // (블렌드 One + One, 알파는 기존 값 유지).
    // 피부가 아닌 픽셀은 0 (조도 0 × 알베도) — hdr 그대로.
    if (sssParams2.x > 0.5f)
    {
        return float4(skin ? result * sssAlbedo.Load(int3(pixel, 0)).rgb : float3(0.0f, 0.0f, 0.0f), 0.0f);
    }
    return float4(result, 0.0f);
}
