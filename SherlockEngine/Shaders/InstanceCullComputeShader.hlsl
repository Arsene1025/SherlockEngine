// GPU 컬링 (4단계): 후보 하나 = 배치에 든 항목 하나.
// 구가 절두체 안이면 배치의 InstanceCount 를 원자적으로 하나 올리고,
// 돌려받은 이전 값(배치 안 자리)에 오브젝트 번호를 씀.
// 그래서 스트림 [streamBase, streamBase + InstanceCount) 에 보이는 것만 빈틈없이 모임.
// 자리 순서는 스레드 실행 순서라 프레임마다 다를 수 있음 —
// 불투명이라 깊이 테스트가 결과를 정하므로 화면은 같음 (같은 깊이로 겹치는 면은 예외).
#include "InstanceCull.hlsli"

[numthreads(INSTANCE_CULL_GROUP_SIZE, 1, 1)]
void CS_InstanceCull(uint3 id : SV_DispatchThreadID)
{
    const uint i = id.x;
    if (i >= cullCandidateCount)
    {
        return;
    }
    const CullCandidate c = cullCandidates[i];
    if (!SphereInFrustum(c.sphere))
    {
        return;
    }
    uint slot;
    cullArgs.InterlockedAdd(c.batch * CULL_ARGS_STRIDE + 4, 1u, slot);
    const uint streamBase = cullBatches[c.batch].streamBase;
    cullStream.Store((streamBase + slot) * 4, c.object);
}
