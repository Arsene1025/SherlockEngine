#define RAIN_DRAW
#include "Rain.hlsli"

// 튐 물방울 PS: 쿼드에 내접한 타원 (가운데가 가장 밝고 가장자리로 갈수록 0).
// quad.x = 가로 −1..1, quad.y = 길이 방향 −1..1.
// 면에서 막 떠오르거나 내려앉는 물방울은 장면 깊이와 가까워 소프트 페이드로 흐려짐 (면을 뚫어 보이지 않게).
// 플립북 쿼드: quad·quad2 = 이번·다음 프레임의 아틀라스 uv, extra.y = 둘 사이 비율 (0..1).
// 물방울 쿼드는 extra.y = −1 이라 물방울과 플립북을 함께 그리는 방식에서도 쿼드마다 갈림
// (쿼드 안에서는 같은 값 — 2×2 픽셀 묶음이 같은 쪽으로 감).
// 밉은 3 까지만 씀 (그 아래는 이웃 칸이 섞임), 밉 계산 (기울기) 은 분기 밖에서 함.
// 플립북의 소프트 페이드 거리는 빌보드 크기의 0.1 배임.
float4 PS_RainSplash(RainVSOutput input) : SV_TARGET
{
    float shape;
    float softDistance = 0.15f * rainSoftDistance;
    const float lod = min(rainSplashTexture.CalculateLevelOfDetail(rainSplashSampler, input.quad), 3.0f);
    if (input.extra.y >= 0.0f)
    {
        // 세운 빌보드는 위에서 내려다볼수록 바닥과 깊이가 가까워짐 —
        // 물방울의 4.5 cm 로 흐리면 왕관 (높이 ≈ 크기의 1/3) 이 거의 사라짐
        softDistance = 0.1f * rainSplashFlipbookSize;
        const float a = rainSplashTexture.SampleLevel(rainSplashSampler, input.quad, lod).r;
        const float b = rainSplashTexture.SampleLevel(rainSplashSampler, input.quad2, lod).r;
        shape = lerp(a, b, input.extra.y);
    }
    else
    {
        shape = saturate(1.0f - dot(input.quad, input.quad));
    }
    const float soft = RainSoftFade(input.position, input.extra.x, softDistance);
    return float4(input.color * (shape * soft), 0.0f);
}
