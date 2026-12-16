#include "Dof.hlsli"

// 피사계 심도 ④ 모으기 (docs/features/dof/dof-plan.html 3.5, scatter-as-gather).
// 반해상도 픽셀마다:
//   찾는 반경 R = max(넓힌 타일의 앞·뒤 최대, 이 픽셀의 |r|).
//     1 px 보다 작으면 흐릴 것이 없음 → 앞 = 0, 뒤 = 이 픽셀 색.
//   표본: 가운데 + 고리 k (1..N) 에 8k 개, 반지름 k · R / N (전체 해상도 픽셀).
//     고리 수 N = dofMode.y (2~4 → 25·49·81 개).
//   표본 하나는 넓이 π · step² / 4 를 맡음.
//     step = R / N 이며 가운데 원과 각 고리 띠를 표본 수로 나눈 넓이가 모두 같음.
//   아래 덮임·가중치 식의 r 은 부호를 뗀 반경 크기임 (앞 필드는 −r, 뒤 필드는 max(r, 0)).
//   표본의 CoC 반경 r 이 이 픽셀까지의 거리 ds 에 닿으면 받음:
//     덮임 = saturate((r − ds) / step + 0.5).
//   가중치 = 덮임 × (step² / 4) / max(r², step² / 4) —
//     표본이 자기 색을 π r² 에 퍼뜨린다고 보고 이 픽셀에 떨어지는 몫 (에너지 보존).
//     그래서 반경 r 이 고른 넓은 면 안에서는 받은 가중치 합이 약 1 (찾는 반경과 무관),
//     앞 물체 가장자리에서는 약 0.5.
//   앞 필드 (부호 있는 반경 r < −0.5): 이 픽셀 깊이와 상관없이 받음
//     (앞 물체는 뒤의 모든 것을 덮으며 번짐).
//     출력 = (가중 평균 색 × α, α), α = saturate(가중치 합).
//     α 를 곱해 둔 값이라 합성의 쌍선형 보간이 경계에서 어두워지지 않음.
//   뒤 필드 (부호 있는 반경 r ≥ −0.5): 이 픽셀보다 뒤 (반경이 큰) 표본은
//     반경을 2 × max(이 픽셀 반경, 0) 으로 자름 (Gustafsson 2018) —
//     초점이 맞은 앞 물체 위로 배경이 번져 들어오지 않게 함.
//     출력 = (가중 평균 색, 가중치 합).
//   t38 : 반해상도 (rgb, 부호 있는 반경)
//   t39 : 넓힌 타일
//   u0  : 앞 필드 RGBA16F
//   u1  : 뒤 필드 RGBA16F

Texture2D<float4> dofHalfIn : register(t38);
Texture2D<float2> dofTileIn : register(t39);
RWTexture2D<float4> dofNearOut : register(u0);
RWTexture2D<float4> dofFarOut : register(u1);

static const float kDofTwoPi = 6.28318531f;

[numthreads(8, 8, 1)]
void CS_DofGather(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)dofSize.z || id.y >= (uint)dofSize.w) return;

    const int2 halfMax = int2(dofSize.zw) - 1;
    const float4 center = dofHalfIn.Load(int3(id.xy, 0));
    const int2 tile = min(int2(id.xy / 8u), DofTileCount() - 1);
    const float2 tileMax = dofTileIn.Load(int3(tile, 0));
    const float search = max(max(tileMax.x, tileMax.y), abs(center.a));
    if (search < 1.0f)
    {
        dofNearOut[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        dofFarOut[id.xy] = float4(center.rgb, 1.0f);
        return;
    }

    const int rings = clamp((int)dofMode.y, 2, 4);
    const float step = search / rings;
    const float share = 0.25f * step * step;
    const float centerFar = 2.0f * max(center.a, 0.0f);
    float3 nearSum = 0.0f;
    float nearWeight = 0.0f;
    float3 farSum = 0.0f;
    float farWeight = 0.0f;

    [loop]
    for (int ring = 0; ring <= rings; ++ring)
    {
        const int count = ring == 0 ? 1 : 8 * ring;
        const float distance = ring * step;
        [loop]
        for (int i = 0; i < count; ++i)
        {
            const float angle = (i + 0.5f * (ring & 1)) * kDofTwoPi / count;
            const float2 offset = float2(cos(angle), sin(angle)) * distance;    // 전체 해상도 픽셀
            const int2 c = clamp(int2(floor(float2(id.xy) + offset * 0.5f + 0.5f)), int2(0, 0), halfMax);
            const float4 s = dofHalfIn.Load(int3(c, 0));
            if (s.a < -0.5f)
            {
                const float r = -s.a;
                const float w = saturate((r - distance) / step + 0.5f) * share / max(r * r, share);
                nearSum += s.rgb * w;
                nearWeight += w;
            }
            else
            {
                float r = max(s.a, 0.0f);
                if (s.a > center.a)
                {
                    r = min(r, centerFar);   // 이 픽셀보다 뒤의 표본
                }
                const float w = saturate((r - distance) / step + 0.5f) * share / max(r * r, share);
                farSum += s.rgb * w;
                farWeight += w;
            }
        }
    }

    const float alpha = saturate(nearWeight);
    const float3 nearColor = nearWeight > 0.0f ? nearSum / nearWeight : 0.0f;
    dofNearOut[id.xy] = float4(nearColor * alpha, alpha);
    dofFarOut[id.xy] = farWeight > 0.0f ? float4(farSum / farWeight, farWeight) : float4(center.rgb, 0.0f);
}
