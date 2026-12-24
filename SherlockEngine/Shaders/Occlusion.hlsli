// 가림 컬링 (2단계 Hi-Z, Graphics/RendererOcclusion.cpp). 컴퓨트 네 개가 cbuffer 하나를 같이 씀:
//   CS_OcclusionReset  배치마다 간접 인자 두 벌 (앞 패스·뒤 패스) 을 InstanceCount 0 으로
//   CS_OcclusionEarly  후보마다 지난 프레임 피라미드·지난 카메라로 검사. 보일 것 같으면 앞 패스 인자에, 아니면 flags = 1 로 미룸
//   CS_HiZBuild        앞 패스가 그린 깊이를 8·16·32·64 픽셀 칸의 최댓값 (가장 먼 깊이) 으로 줄임
//   CS_OcclusionLate   미룬 후보를 방금 만든 피라미드·이번 카메라로 다시 검사. 보이면 뒤 패스 인자에
// 앞 패스의 판정은 틀려도 됨 (잘못 뺀 것은 뒤 패스가 그리고, 잘못 남긴 것은 깊이 테스트가 버림). 화면을 정하는 것은 뒤 패스의 검사라
// 카메라가 빨리 움직여도 물체가 늦게 나타나지 않음.
// 구조체 배치는 Graphics/ShaderConstants.h 의 OcclusionCullConstants · OcclusionCandidate · CullBatch 와 같아야 함.
#ifndef OCCLUSION_HLSLI
#define OCCLUSION_HLSLI

#define OCCLUSION_GROUP_SIZE 64   // kInstanceCullGroupSize
#define OCCLUSION_ARGS_STRIDE 20  // kCullArgsStride

cbuffer OcclusionCull : register(b0)
{
    float4x4 occViewProj;       // 이번 프레임, 지터 없음
    float4x4 occPrevViewProj;   // 피라미드를 만든 지난 프레임, 지터 없음
    uint occBatchCount;
    uint occCandidateCount;
    uint occPrevValid;   // 0 = 피라미드에 쓸 만한 내용이 없음 (앞 패스가 전부 그림)
    uint occPad;
    uint2 occViewSize;   // 깊이 텍스처 크기 (픽셀)
    uint2 occGroups;     // 64 픽셀 칸 수
};

// 피라미드는 raw 버퍼 하나에 단계를 이어 담음 (텍스처 밉이면 밉마다 상태 전이가 필요한데 RHI 에 없음).
// 단계 L 의 칸 한 변 = 8 << L 픽셀, 크기 = occGroups * (8 >> L).
uint HiZLevelOffset(uint level)
{
    const uint n = occGroups.x * occGroups.y;
    return level == 0 ? 0 : (level == 1 ? 64 * n : (level == 2 ? 80 * n : 84 * n));
}

uint HiZAddress(uint level, uint2 tile)
{
    return (HiZLevelOffset(level) + tile.y * (occGroups.x * (8u >> level)) + tile.x) * 4;
}

#ifdef OCCLUSION_CULL
struct OcclusionCandidate
{
    float3 center;   // 월드 축 정렬 상자
    uint object;     // m_objects 번호 (스트림 값)
    float3 extent;
    uint batch;
};

struct CullBatch
{
    uint indexCount;
    uint startIndex;
    int baseVertex;
    uint streamBase;
};

StructuredBuffer<OcclusionCandidate> occCandidates : register(t0);
StructuredBuffer<CullBatch> occBatches : register(t1);
RWByteAddressBuffer occArgs : register(u0);      // [앞 패스 배치들][뒤 패스 배치들]
RWByteAddressBuffer occStream : register(u1);    // [앞 패스 번호들][뒤 패스 번호들]
RWByteAddressBuffer occFlags : register(u2);     // 후보마다 1 = 앞 패스가 미룸
RWByteAddressBuffer occPyramid : register(u3);   // 읽기만 (뒤 패스 직전에 쓴 것을 UAV 배리어로 이어 읽음)

// 상자 전체가 피라미드의 깊이보다 뒤면 true. 확실하지 않으면 (near 평면에 걸침 · 화면에서 너무 큼) false.
bool IsOccluded(float3 center, float3 extent, float4x4 viewProjection)
{
    float2 lo = float2(1e9, 1e9);
    float2 hi = float2(-1e9, -1e9);
    float nearest = 1.0;
    bool crossesNear = false;
    [unroll]
    for (uint i = 0; i < 8; ++i)
    {
        const float3 corner = center + extent * float3((i & 1) ? 1.0 : -1.0, (i & 2) ? 1.0 : -1.0, (i & 4) ? 1.0 : -1.0);
        const float4 clip = mul(float4(corner, 1.0), viewProjection);
        crossesNear = crossesNear || clip.w <= 1e-3 || clip.z <= 0.0;
        const float3 ndc = clip.xyz / max(clip.w, 1e-3);
        lo = min(lo, ndc.xy);
        hi = max(hi, ndc.xy);
        nearest = min(nearest, ndc.z);
    }
    if (crossesNear)
    {
        return false;
    }
    // NDC → 픽셀 (y 뒤집힘). 깊이는 TAA 지터 (반 픽셀 이하) 가 든 행렬로 그렸으므로 사방으로 여유를 둠
    const float2 size = float2(occViewSize);
    const float2 minPixel = float2(lo.x * 0.5 + 0.5, 0.5 - hi.y * 0.5) * size - 1.5;
    const float2 maxPixel = float2(hi.x * 0.5 + 0.5, 0.5 - lo.y * 0.5) * size + 1.5;
    if (maxPixel.x < 0.0 || maxPixel.y < 0.0 || minPixel.x >= size.x || minPixel.y >= size.y)
    {
        return false;   // 그 카메라의 화면 밖이라 알 수 없음
    }
    const uint2 first = uint2(clamp(minPixel, 0.0, size - 1.0));
    const uint2 last = uint2(clamp(maxPixel, 0.0, size - 1.0));
    // 덮는 칸이 가로세로 8 개 이하인 가장 촘촘한 단계
    uint level = 0;
    [loop]
    while (level < 3 && any((last >> (3 + level)) - (first >> (3 + level)) >= 8))
    {
        ++level;
    }
    const uint2 firstTile = first >> (3 + level);
    const uint2 lastTile = last >> (3 + level);
    if (any(lastTile - firstTile >= 24))
    {
        return false;
    }
    // D24 한 눈금 (6e-8) 과 투영 오차보다 큰 여유
    const float limit = nearest - 1e-6;
    bool hidden = true;
    [loop]
    for (uint y = firstTile.y; y <= lastTile.y && hidden; ++y)
    {
        [loop]
        for (uint x = firstTile.x; x <= lastTile.x && hidden; ++x)
        {
            hidden = asfloat(occPyramid.Load(HiZAddress(level, uint2(x, y)))) < limit;
        }
    }
    return hidden;
}

// phase 0 = 앞 패스, 1 = 뒤 패스. 받은 자리에 오브젝트 번호를 씀 (InstanceCullComputeShader 와 같은 방식)
void AppendInstance(OcclusionCandidate c, uint phase)
{
    uint slot;
    occArgs.InterlockedAdd((phase * occBatchCount + c.batch) * OCCLUSION_ARGS_STRIDE + 4, 1u, slot);
    occStream.Store((phase * occCandidateCount + occBatches[c.batch].streamBase + slot) * 4, c.object);
}
#endif

#endif
