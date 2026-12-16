#include "Dof.hlsli"

// 피사계 심도 ② 준비 (docs/features/dof/dof-plan.html 3.5). 반해상도 픽셀 하나 = 전체 해상도 2 × 2.
//   색: 네 픽셀을 밝기 역가중 (w = 1 / (1 + 밝기), Karis) 으로 평균 —
//     아주 밝은 픽셀 하나가 반해상도 픽셀 전체를 덮어쓰지 않게.
//   CoC: 네 픽셀 중 가장 가까운 깊이의 반경 — 경계에서 앞 물체 쪽으로 (앞 필드가 경계를 덮는 쪽이 덜 눈에 띔).
//   하늘 (깊이 1) 은 far 평면 거리라 뒤 필드 반경 (상한으로 잘림).
//   t13 : hdr (TAA 결과)
//   t23 : 깊이 (DepthRead)
//   t42 : 초점 버퍼 (x = S)
//   u0  : 반해상도 RGBA16F (rgb = 색, a = 부호 있는 반경)

Texture2D<float4> dofInput : register(t13);
Texture2D<float> dofDepth : register(t23);
StructuredBuffer<float4> dofFocusIn : register(t42);
RWTexture2D<float4> dofHalfOut : register(u0);

[numthreads(8, 8, 1)]
void CS_DofPrepare(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)dofSize.z || id.y >= (uint)dofSize.w) return;

    const int2 maxCoord = int2(dofSize.xy) - 1;   // 높이가 홀수면 (예: 443) 마지막 행은 같은 픽셀을 두 번 읽음
    const int2 base = int2(id.xy) * 2;
    float3 sum = 0.0f;
    float weightSum = 0.0f;
    float nearest = 1.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 c = min(base + int2(i & 1, i >> 1), maxCoord);
        const float3 color = dofInput.Load(int3(c, 0)).rgb;
        const float w = 1.0f / (1.0f + DofLuma(color));
        sum += color * w;
        weightSum += w;
        nearest = min(nearest, dofDepth.Load(int3(c, 0)));
    }
    const float radius = DofCocRadius(DofViewDepth(nearest), dofFocusIn[0].x);
    dofHalfOut[id.xy] = float4(sum / weightSum, radius);
}
