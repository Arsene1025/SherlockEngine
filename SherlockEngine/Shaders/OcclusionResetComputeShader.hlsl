// 가림 컬링: 배치마다 간접 인자 두 벌을 처음 값으로 (Shaders/Occlusion.hlsli)
#define OCCLUSION_CULL
#include "Occlusion.hlsli"

[numthreads(OCCLUSION_GROUP_SIZE, 1, 1)]
void CS_OcclusionReset(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= occBatchCount)
    {
        return;
    }
    const CullBatch batch = occBatches[id.x];
    [unroll]
    for (uint phase = 0; phase < 2; ++phase)
    {
        const uint offset = (phase * occBatchCount + id.x) * OCCLUSION_ARGS_STRIDE;
        occArgs.Store(offset + 0, batch.indexCount);
        occArgs.Store(offset + 4, 0u);
        occArgs.Store(offset + 8, batch.startIndex);
        occArgs.Store(offset + 12, asuint(batch.baseVertex));
        occArgs.Store(offset + 16, phase * occCandidateCount + batch.streamBase);
    }
}
