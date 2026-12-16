#include "Tsr.hlsli"

// TSR 준비 (렌더 크기, 8×8 묶음 하나 = 거친 밝기 한 칸). docs/features/tsr/tsr-plan.html.
// 픽셀마다:
//   (1) 다음 프레임 몫의 재구성 깊이를 지움 (u1, 두 장 핑퐁 — 이번 프레임 것은 지난 프레임이 지워 둠)
//   (2) 재구성 깊이 (FSR2 ReconstructPrevDepth):
//       3×3 에서 가장 가까운 깊이와 그 속도로 "이 표본이 지난 프레임에 있던 자리" 를 구하고,
//       그 자리를 둘러싼 렌더 픽셀 2×2 (쌍선형 무게 > 0.01) 에 깊이를 InterlockedMin 으로 씀.
//       누적 패스가 이 값과 이번 깊이를 비교해
//       "지난 프레임에 이 자리를 더 가까운 것이 가렸다" (드러남) 를 찾음.
//       이번 프레임 깊이만 쓰므로 카메라가 서 있으면 지터로 가는 선이 깊이 버퍼에
//       들어왔다 빠졌다 해도 거절이 생기지 않음 (속도 0.1 출력 픽셀 이하는 0 으로 봄)
//   (3) 잠금 밝기 (TsrLockInputLuma) → u2
//   (4) 거친 밝기: 묶음 안 픽셀마다 노출을 곱한 밝기의 로그를 구해 평균 내고 exp 를 취한 값 (기하 평균)
//       → u3 (렌더/8). 잠금 풀기 판정 (빛 변화) 에 씀
//   (5) 반응 마스크 (FSR2 GenerateReactiveMask 의 생각):
//       효과 패스 (파티클·비·궤적) 전후 색의 톤매핑 차 × 배율, 최대 0.9 → u4.
//       효과 패스를 그리지 않거나 반응 마스크를 끈 프레임은 0
Texture2D<float4> tsrOpaque : register(t0);
RWTexture2D<uint> tsrReconDepth : register(u0);
RWTexture2D<uint> tsrReconClear : register(u1);
RWTexture2D<float> tsrLockLumaOut : register(u2);
RWTexture2D<float> tsrCoarseLumaOut : register(u3);
RWTexture2D<unorm float> tsrReactiveOut : register(u4);

static const float kReconWeightThreshold = 0.01f;   // FSR2 fReconstructedDepthBilinearWeightThreshold

groupshared float gsLogLuma[64];
groupshared float gsCount[64];

[numthreads(8, 8, 1)]
void CS_TsrPrepare(uint3 id : SV_DispatchThreadID, uint3 groupId : SV_GroupID, uint groupIndex : SV_GroupIndex)
{
    const int2 p = int2(id.xy);
    const int2 size = int2(tsrSize.xy);
    const bool inside = all(p < size);
    float logLuma = 0.0f;
    float count = 0.0f;
    if (inside)
    {
        tsrReconClear[p] = asuint(1.0f);   // 먼 평면 (표준 Z)

        // (2) 3×3 에서 가장 가까운 깊이 (표준 Z: 작을수록 가까움)
        float nearest = 1.0f;
        int2 nearestPixel = p;
        [unroll] for (int y = -1; y <= 1; ++y)
        {
            [unroll] for (int x = -1; x <= 1; ++x)
            {
                const int2 q = clamp(p + int2(x, y), int2(0, 0), size - 1);
                const float d = tsrDepth.Load(int3(q, 0));
                if (d < nearest)
                {
                    nearest = d;
                    nearestPixel = q;
                }
            }
        }
        float2 velocity = tsrVelocity.Load(int3(nearestPixel, 0));
        if (length(velocity * tsrSize.zw) <= 0.1f) velocity = 0.0f;
        const float2 prevPos = ((float2(p) + 0.5f) / tsrSize.xy - velocity) * tsrSize.xy - 0.5f;
        const int2 base = int2(floor(prevPos));
        const float2 f = prevPos - float2(base);
        const float weights[4] = { (1.0f - f.x) * (1.0f - f.y), f.x * (1.0f - f.y), (1.0f - f.x) * f.y, f.x * f.y };
        const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
        [unroll] for (int i = 0; i < 4; ++i)
        {
            const int2 q = base + offsets[i];
            if (weights[i] > kReconWeightThreshold && all(q >= 0) && all(q < size))
            {
                InterlockedMin(tsrReconDepth[q], asuint(nearest));
            }
        }

        // (3)·(4)
        const float3 rgb = max(tsrColor.Load(int3(p, 0)).rgb, 0.0f);
        tsrLockLumaOut[p] = TsrLockInputLuma(rgb);
        const float luminance = dot(rgb * tsrExtra.x, float3(0.2126f, 0.7152f, 0.0722f));
        logLuma = log(max(luminance, 1e-5f));
        count = 1.0f;

        // (5)
        float reactive = 0.0f;
        if (tsrOptions.z > 0.0f)
        {
            const float3 opaque = max(tsrOpaque.Load(int3(p, 0)).rgb, 0.0f);
            const float3 diff = abs(TsrTonemap(rgb * tsrExtra.x) - TsrTonemap(opaque * tsrExtra.x));
            reactive = min(0.9f, max(diff.r, max(diff.g, diff.b)) * tsrOptions.z);
        }
        tsrReactiveOut[p] = reactive;
    }

    gsLogLuma[groupIndex] = logLuma;
    gsCount[groupIndex] = count;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for (uint stride = 32; stride > 0; stride >>= 1)
    {
        if (groupIndex < stride)
        {
            gsLogLuma[groupIndex] += gsLogLuma[groupIndex + stride];
            gsCount[groupIndex] += gsCount[groupIndex + stride];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (groupIndex == 0)
    {
        tsrCoarseLumaOut[int2(groupId.xy)] = exp(gsLogLuma[0] / max(gsCount[0], 1.0f));
    }
}
