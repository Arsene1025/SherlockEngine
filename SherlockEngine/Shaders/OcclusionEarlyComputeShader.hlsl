// 가림 컬링 앞 패스: 지난 프레임 피라미드로 어림잡아 보일 것만 먼저 그림 (Shaders/Occlusion.hlsli)
#define OCCLUSION_CULL
#include "Occlusion.hlsli"

[numthreads(OCCLUSION_GROUP_SIZE, 1, 1)]
void CS_OcclusionEarly(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= occCandidateCount)
    {
        return;
    }
    const OcclusionCandidate c = occCandidates[id.x];
    bool later = false;
    [branch]
    if (occPrevValid != 0)
    {
        later = IsOccluded(c.center, c.extent, occPrevViewProj);
    }
    occFlags.Store(id.x * 4, later ? 1u : 0u);
    if (!later)
    {
        AppendInstance(c, 0);
    }
}
