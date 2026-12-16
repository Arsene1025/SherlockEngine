#include "Dof.hlsli"

// 피사계 심도 ① 초점 (docs/features/dof/dof-plan.html 3.4).
// 그룹 하나 (64 스레드) 를 디스패치함.
//   수동·오브젝트 방식: 목표 = dofFocus.x (CPU 가 정함).
//   화면 점 방식: dofFocus.zw 둘레 8 × 8 격자 (간격 = 화면 높이의 1 %) 의 깊이를 읽어
//     하늘 (깊이 1) 을 빼고 정렬, 중앙값이 목표.
//     하늘뿐이면 지난 목표를 유지 (처음이면 수동 거리).
//   그 다음 S = lerp(지난 S, 목표, k), k = 1 − exp(−dt · 빠르기).
//   리셋이거나 빠르기가 0 이면 식 대신 k = 1 을 쓰며, 이때는 지난 값을 읽지 않음 —
//     처음 만든 버퍼의 값은 정해져 있지 않아 NaN 일 수 있음 (lerp(NaN, 목표, 1) 도 NaN).
//   S 는 f + 1 cm 보다 작아지지 않게 자름 (S ≤ f 이면 CoC 식의 분모가 0·음수).
//   t23 : 깊이 (DepthRead)
//   u2  : 초점 버퍼 float4 하나: x = S, y = 목표

Texture2D<float> dofDepth : register(t23);
RWStructuredBuffer<float4> dofFocusBuffer : register(u2);

static const float kSkyKey = 1.0e30f;   // 하늘 표본 — 정렬하면 뒤로 감
groupshared float gsDepth[64];

[numthreads(64, 1, 1)]
void CS_DofFocus(uint gi : SV_GroupIndex)
{
    float target = dofFocus.x;
    const bool reset = dofFocus.y >= 1.0f;
    if (dofMode.x > 0.5f && dofMode.x < 1.5f)
    {
        const int2 size = int2(dofSize.xy);
        const float spacing = max(1.0f, dofSize.y * 0.01f);
        const float2 cell = float2(gi % 8u, gi / 8u) - 3.5f;
        const int2 pixel = clamp(int2(dofFocus.zw * dofSize.xy + cell * spacing), int2(0, 0), size - 1);
        const float device = dofDepth.Load(int3(pixel, 0));
        gsDepth[gi] = device < 1.0f ? DofViewDepth(device) : kSkyKey;
        GroupMemoryBarrierWithGroupSync();
        // 바이토닉 정렬 (64 개, 오름차순). 두 스레드가 같은 쌍을 읽고, 번호가 작은 쪽만 씀
        for (uint k = 2u; k <= 64u; k <<= 1u)
        {
            for (uint j = k >> 1u; j > 0u; j >>= 1u)
            {
                const uint partner = gi ^ j;
                const float a = gsDepth[gi];
                const float b = gsDepth[partner];
                GroupMemoryBarrierWithGroupSync();
                if (partner > gi)
                {
                    const bool ascending = (gi & k) == 0u;
                    if ((a > b) == ascending)
                    {
                        gsDepth[gi] = b;
                        gsDepth[partner] = a;
                    }
                }
                GroupMemoryBarrierWithGroupSync();
            }
        }
        if (gi == 0u)
        {
            uint valid = 0u;
            for (uint i = 0u; i < 64u; ++i)
            {
                valid += gsDepth[i] < kSkyKey * 0.5f ? 1u : 0u;
            }
            if (valid > 0u)
            {
                target = gsDepth[valid / 2u];
            }
            else if (!reset)
            {
                target = dofFocusBuffer[0].y;   // 하늘뿐: 지난 목표 유지
            }
        }
    }
    if (gi == 0u)
    {
        const float minimum = dofLens.y + 0.01f;
        target = max(target, minimum);
        float s = target;
        if (!reset)
        {
            const float previous = dofFocusBuffer[0].x;
            s = previous > 0.0f && previous < 1.0e20f ? lerp(previous, target, dofFocus.y) : target;   // NaN 이면 비교가 거짓 → 목표
        }
        dofFocusBuffer[0] = float4(max(s, minimum), target, 0.0f, 0.0f);
    }
}
