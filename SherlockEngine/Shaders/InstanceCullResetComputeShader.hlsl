// GPU 컬링 리셋 (4단계): 배치마다 간접 인자를 처음 값으로. InstanceCount 는 0 — 컬링 CS 가 보이는 수만큼 올림.
// UAV 클리어 대신 셰이더로 씀 (파티클 Args CS 와 같은 방식). 끝난 뒤 UAV 배리어를 두고 컬링 CS 를 돌림.
#include "InstanceCull.hlsli"

[numthreads(INSTANCE_CULL_GROUP_SIZE, 1, 1)]
void CS_InstanceCullReset(uint3 id : SV_DispatchThreadID)
{
    const uint b = id.x;
    if (b >= cullBatchCount)
    {
        return;
    }
    const CullBatch batch = cullBatches[b];
    const uint offset = b * CULL_ARGS_STRIDE;
    cullArgs.Store(offset + 0, batch.indexCount);         // IndexCountPerInstance
    cullArgs.Store(offset + 4, 0u);                       // InstanceCount (컬링 CS 가 셈)
    cullArgs.Store(offset + 8, batch.startIndex);         // StartIndexLocation
    cullArgs.Store(offset + 12, asuint(batch.baseVertex)); // BaseVertexLocation
    cullArgs.Store(offset + 16, batch.streamBase);        // StartInstanceLocation (슬롯 1 스트림의 배치 구간 시작)
}
