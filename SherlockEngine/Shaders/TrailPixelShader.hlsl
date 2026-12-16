#include "Trail.hlsli"

// 검 궤적 PS: 텍스처 없이 값 노이즈로 연기 줄무늬를 만듦
// (docs/features/sword-trail/sword-trail-plan.html 4.5).
//
//   줄무늬  — 노이즈 좌표를 (칼날 위치 × 줄 수, 생긴 시각) 으로 잡아 칼날 방향으로만 촘촘
//           → 휘두른 방향으로 길게 늘어난 가는 줄.
//           생긴 시각(birth)을 쓰므로 무늬가 면에 붙어 있음 (나이를 쓰면 면을 따라 미끄러짐).
//           시간으로 조금씩 흘려 연기처럼 만듦.
//   흔들림  — 오래된 부분일수록 칼날 위치를 낮은 주파수 노이즈로 비틀어 줄이 구불구불 퍼짐.
//   침식    — 나이 × erosion 을 문턱으로 노이즈를 깎음 → 옅은 줄부터 끊어지며 사라짐.
//   머리    — 새 부분(나이 0 근처)·칼끝 쪽을 HDR 로 밝힘 (블룸).
// 블렌드는 파티클과 같은 프리멀티플라이드 PSO:
// 가산은 (색 × 알파, 0), 알파 모드는 (색 × 알파, 알파) 를 냄.
float4 PS_Trail(TrailVSOutput input) : SV_TARGET
{
    const float u = saturate(input.uv.x);
    const float v = input.uv.y;

    // 오래될수록 줄이 구불구불 퍼짐 (u 에 비례하는 비틀림)
    const float wobble = TrailValueNoise(float2(input.birth * 3.0f + trailTime * 0.35f, v * 2.0f)) - 0.5f;
    const float vWarp = v + wobble * 0.18f * u;

    // 칼날 방향으로 촘촘한 줄무늬 + 더 가는 줄
    const float broad = TrailFbm(float2(vWarp * trailStreaks, input.birth * 6.0f + trailTime * 0.5f));
    const float fine = TrailValueNoise(float2(vWarp * trailStreaks * 3.1f, input.birth * 14.0f + trailTime * 0.8f));
    const float shape = broad * 0.7f + fine * 0.3f;

    // 침식: 나이가 들수록 문턱이 올라가 낮은 값부터 사라짐
    const float threshold = u * trailErosion;
    const float mask = smoothstep(threshold - 0.12f, threshold + 0.12f, shape);

    // 밑동 쪽은 넓게, 칼끝 쪽은 좁게 흐려짐. 수명에 따라 페이드
    const float edge = smoothstep(0.0f, 0.3f, v) * smoothstep(1.0f, 0.93f, v);
    const float fade = pow(1.0f - u, 1.5f);

    float soft = 1.0f;
    if (trailSoftDistance > 0.0f)
    {
        const float sceneZ = ViewDepthFromDevice(trailSceneDepth.Load(int3(input.position.xy, 0)));
        soft = saturate((sceneZ - input.viewZ) / trailSoftDistance);
    }

    const float alpha = trailOpacity * mask * edge * fade * soft;
    // 새 부분 · 칼끝이 밝고, 줄 안에서도 밝기가 흔들림
    const float head = 1.0f + trailHeadGlow * exp(-u * 12.0f) * v;
    const float3 color = trailColor * head * (0.55f + 0.45f * shape);

    if (trailBlendMode == 0) return float4(color * alpha, 0.0f);
    return float4(color * alpha, alpha);
}
