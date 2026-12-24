// 가림 컬링 깊이 피라미드 (Shaders/Occlusion.hlsli). 그룹 하나 = 64×64 픽셀, 스레드 하나 = 8×8 픽셀. 네 단계를 한 번에 만들므로
// 단계 사이 배리어가 없음. 값은 칸 안의 최댓값 = 가장 먼 깊이 (하늘 1.0 이면 아무것도 가리지 않음).
#include "Occlusion.hlsli"

Texture2D<float> sceneDepth : register(t23);
RWByteAddressBuffer hizOut : register(u0);

groupshared float gsDepth[64];

[numthreads(8, 8, 1)]
void CS_HiZBuild(uint3 id : SV_DispatchThreadID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    // 화면 밖 픽셀은 Load 가 0 을 돌려줌 → 최댓값에 영향 없음
    float farthest = 0.0;
    [unroll]
    for (uint y = 0; y < 8; ++y)
    {
        [unroll]
        for (uint x = 0; x < 8; ++x)
        {
            farthest = max(farthest, sceneDepth.Load(int3(id.xy * 8 + uint2(x, y), 0)));
        }
    }
    hizOut.Store(HiZAddress(0, id.xy), asuint(farthest));
    gsDepth[index] = farthest;
    GroupMemoryBarrierWithGroupSync();

    if ((local.x & 1) == 0 && (local.y & 1) == 0)
    {
        farthest = max(max(gsDepth[index], gsDepth[index + 1]), max(gsDepth[index + 8], gsDepth[index + 9]));
        hizOut.Store(HiZAddress(1, id.xy >> 1), asuint(farthest));
        gsDepth[index] = farthest;
    }
    GroupMemoryBarrierWithGroupSync();

    if ((local.x & 3) == 0 && (local.y & 3) == 0)
    {
        farthest = max(max(gsDepth[index], gsDepth[index + 2]), max(gsDepth[index + 16], gsDepth[index + 18]));
        hizOut.Store(HiZAddress(2, id.xy >> 2), asuint(farthest));
        gsDepth[index] = farthest;
    }
    GroupMemoryBarrierWithGroupSync();

    if (index == 0)
    {
        farthest = max(max(gsDepth[0], gsDepth[4]), max(gsDepth[32], gsDepth[36]));
        hizOut.Store(HiZAddress(3, id.xy >> 3), asuint(farthest));
    }
}
