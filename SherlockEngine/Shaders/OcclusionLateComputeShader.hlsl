// 가림 컬링 뒤 패스: 앞 패스가 미룬 후보를 이번 프레임 깊이로 다시 검사 (Shaders/Occlusion.hlsli)
#define OCCLUSION_CULL
#include "Occlusion.hlsli"

[numthreads(OCCLUSION_GROUP_SIZE, 1, 1)]
void CS_OcclusionLate(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= occCandidateCount)
    {
        return;
    }
    if (occFlags.Load(id.x * 4) == 0)
    {
        return;
    }
    const OcclusionCandidate c = occCandidates[id.x];
    if (!IsOccluded(c.center, c.extent, occViewProj))
    {
        AppendInstance(c, 1);
    }
}
