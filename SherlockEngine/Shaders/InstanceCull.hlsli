// GPU 컬링 (docs/features/rhi-features/rhi-features-plan.html 4단계). 컴퓨트 두 개가 같은 셋 (Layout_InstanceCull) 을 씀:
//   CS_InstanceCullReset  (배치당 스레드 하나): 간접 인자 {indexCount, 0, startIndex, baseVertex, streamBase} 를 씀
//   CS_InstanceCull       (후보당 스레드 하나): 구가 절두체 안이면 InstanceCount 를 원자적으로 하나 올리고,
//                         받은 자리에 오브젝트 번호를 씀
// CPU (Renderer::DrawItems) 는 CommandList::DrawIndexedInstancedIndirect 로
// 배치마다 인자 20 B 를 읽는 간접 드로우를 한 번씩 부름 — 무엇이 보이는지 모름.
// 구조체 배치는 Graphics/ShaderConstants.h 의 InstanceCullConstants · CullCandidate · CullBatch 와 같아야 함.
#ifndef INSTANCE_CULL_HLSLI
#define INSTANCE_CULL_HLSLI

#define INSTANCE_CULL_GROUP_SIZE 64   // kInstanceCullGroupSize
#define CULL_ARGS_STRIDE 20           // kCullArgsStride (D3D12_DRAW_INDEXED_ARGUMENTS)

cbuffer InstanceCull : register(b0)   // C++ InstanceCullConstants (Renderer.cpp kConstantBuffers 표)
{
    float4 cullPlanes[6];   // CPU Frustum::planes 그대로 (xyz 안쪽 법선, w = d)
    uint cullPlaneCount;
    uint cullCandidateCount;
    uint cullBatchCount;
    uint cullPad;
};

struct CullCandidate
{
    float4 sphere;   // 월드 경계 구 (xyz 중심, w 반지름)
    uint object;     // m_objects 번호 (t21 InstanceData 의 번호)
    uint batch;
    uint2 pad;
};

struct CullBatch
{
    uint indexCount;
    uint startIndex;
    int baseVertex;
    uint streamBase;   // 스트림에서 이 배치 구간의 시작 = StartInstanceLocation
};

StructuredBuffer<CullCandidate> cullCandidates : register(t0);
StructuredBuffer<CullBatch> cullBatches : register(t1);
RWByteAddressBuffer cullArgs : register(u0);     // 배치 b 의 인자는 바이트 b × 20
RWByteAddressBuffer cullStream : register(u1);   // uint 오브젝트 번호. 그리기 때 슬롯 1 정점 버퍼 (INSTANCE)

// Frustum::Intersects 와 같은 식: 어느 평면이든 구 전체가 바깥이면 false.
// 곱셈·덧셈 순서도 CPU 와 맞춤 (경계에 걸친 구만 float 오차로 갈릴 수 있음).
bool SphereInFrustum(float4 s)
{
    [loop]
    for (uint i = 0; i < cullPlaneCount; ++i)
    {
        const float4 p = cullPlanes[i];
        if (p.x * s.x + p.y * s.y + p.z * s.z + p.w < -s.w)
        {
            return false;
        }
    }
    return true;
}

#endif
