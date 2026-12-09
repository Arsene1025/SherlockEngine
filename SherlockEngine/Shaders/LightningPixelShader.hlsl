#include "Lightning.hlsli"

// 낙뢰 PS: 텍스처 없이 띠 가로 좌표 u 로 단면을 만듦 (docs/features/lightning/lightning-plan.html 3.2·4.4).
//   심   — 가운데 좁은 가우스, 색을 흰색 쪽으로 당김 (아주 밝은 중심)
//   번짐 — 띠 끝까지 옅게 줄어드는 푸른 빛. 넓은 빛 번짐은 뒤따르는 블룸이 만듦
// 깊이: 후처리 단계라 깊이 테스트가 없음 → t23 을 읽어 장면이 앞이면 지우고, softDistance 안에서 부드럽게.
// 출력 알파 0 — 프리멀티플라이드 PSO(One, InvSrcAlpha) 에서 가산이 됨 (궤적의 가산 모드와 같음).
float4 PS_Lightning(LightningVSOutput input) : SV_TARGET
{
    const float a = abs(input.u);
    const float coreScale = max(lightningCoreWidth, 0.02f);
    const float core = exp(-(a / coreScale) * (a / coreScale) * 2.0f);
    const float glow = pow(saturate(1.0f - a), 2.5f) * 0.3f;
    const float peak = max(lightningColor.r, max(lightningColor.g, lightningColor.b));
    const float3 coreColor = lerp(lightningColor, float3(peak, peak, peak), 0.7f);
    float3 color = (lightningColor * glow + coreColor * core) * (input.brightness * lightningCurve);

    const float sceneZ = ViewDepthFromDevice(lightningSceneDepth.Load(int3(input.position.xy, 0)));
    float visible = sceneZ >= input.viewZ ? 1.0f : 0.0f;
    if (lightningSoftDistance > 0.0f)
    {
        visible = saturate((sceneZ - input.viewZ) / lightningSoftDistance);
    }
    return float4(color * visible, 0.0f);
}
