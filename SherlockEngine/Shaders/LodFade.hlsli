// 메시 LOD 크로스페이드 (docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html 2단계).
// LOD_FADE 를 정의한 변형(BasicLodFadeVertexShader + BasicLodFadePixelShader / GBufferLodFadePixelShader)만 씀.
//
// 경계 구간 [farDistance − 띠/2, farDistance + 띠/2) 의 오브젝트는 가까운 메시와 먼 메시를 둘 다 그리고,
// 픽셀마다 같은 잡음 값으로 한쪽만 남김.
// 진행도 f (0 = 가까운 메시만, 1 = 먼 메시만) 는 CPU 가 오브젝트 경계 구 중심과 카메라의 거리로 계산해(DrawItems)
// 인스턴스 스트림(슬롯 1) 번호의 위 비트에 실어 보냄 —
// GPU 가 거리를 다시 재지 않으므로 CPU 의 구간 판정과 어긋나지 않음.
//   비트 0~22   오브젝트 번호 (t21)
//   비트 23     1 = 나타나는 쪽 (먼 메시), 0 = 사라지는 쪽 (가까운 메시)
//   비트 24~31  f × 255 (1~254)
// 나타나는 쪽은 잡음 < f 인 픽셀, 사라지는 쪽은 잡음 ≥ f 인 픽셀만 남기므로 두 메시가 정확히 나눠 가짐
// (같은 자리가 둘 다 비거나 둘 다 칠해지지 않음).
// 잡음은 화면 픽셀 좌표의 Interleaved Gradient Noise —
// Temporal.hlsli 와 같은 식이지만 그 파일은 후처리 텍스처 레지스터(t7·t23·t24)를 선언하므로
// 메시 PS 에서는 include 하지 않고 여기 따로 둠.
#ifndef SHERLOCK_LOD_FADE_HLSLI
#define SHERLOCK_LOD_FADE_HLSLI

static const uint LOD_FADE_OBJECT_MASK = 0x007FFFFFu;
static const uint LOD_FADE_IN_BIT = 0x00800000u;

// 스트림 값 → 부호 있는 진행도 (나타나는 쪽 +f, 사라지는 쪽 −f). VS 가 nointerpolation 으로 PS 에 넘김.
float LodFadeFromInstance(uint packed)
{
    const float f = (packed >> 24) / 255.0f;
    return (packed & LOD_FADE_IN_BIT) != 0u ? f : -f;
}

float LodFadeNoise(float2 pixel)
{
    return frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
}

// svPosition = PS 의 SV_POSITION (픽셀 중심 좌표). 버린 픽셀은 깊이도 G-buffer 도 쓰지 않음.
void LodFadeClip(float4 svPosition, float signedFade)
{
    const float noise = LodFadeNoise(floor(svPosition.xy));
    clip(signedFade > 0.0f ? signedFade - noise - 1.0e-6f : noise + signedFade);
}

#endif // SHERLOCK_LOD_FADE_HLSLI
