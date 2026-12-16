// 반사 프로브 ① 복사
// (docs/features/puddle-water/reflection-probe-plan.html 3.4·4.3,
//  Graphics/RendererReflectionProbe.cpp CaptureReflectionProbe).
// 캡처 뷰 (kProbeResolution², 면 카메라 시야각 90°) 에 그린 hdr·깊이를 원본 큐브의 면 하나·밉 하나에 씀.
// 밉 m 텍셀 하나 = 캡처 2^m × 2^m 칸의 상자 평균.
// 깊이가 1 (아무것도 그리지 않음 = 하늘) 이면 마스크 0, 나머지는 1. 색은 마스크를 곱해 담음 (premultiplied):
//   out.rgb = Σ 색 · 마스크 / 칸 수, out.a = Σ 마스크 / 칸 수
// 면 카메라의 방향·위 벡터가 D3D 큐브 관례 (+X, −X, +Y, −Y, +Z, −Z) 라 캡처 픽셀 (x, y) 가 그대로 면 텍셀 (x, y) 임.
// 블록 (텍셀 하나가 평균 내는 캡처 칸의 한 변 2^m, probeBlock) 의 크기에 따라 두 가지로 나눠 셈
// (probeBlock 은 상수버퍼 값이라 그룹 안에서 같음):
//   블록 ≤ 4 (밉 0~2): 스레드 하나 = 출력 텍셀 하나, 칸 16 개 이하를 혼자 더함. 그룹 수 = ⌈한 변 / 8⌉²
//   블록 ≥ 8 (밉 3~7): 그룹 하나 = 출력 텍셀 하나.
//                      64 스레드가 (블록 / 8)² 칸씩 더하고 그룹 공유 메모리에서 합침. 그룹 수 = 한 변²
//   (처음에는 밉 7 을 스레드 하나가 16,384 칸 더해 캡처 한 번이 GPU 16~27 ms 였음 — reflection-probe-record)

cbuffer ProbeConstants : register(b4)
{
    uint probeFace;     // 쓰는 면 0..5
    uint probeMip;      // 쓰는 밉
    uint probeSize;     // 쓰는 밉의 한 변
    uint probeBlock;    // 원본 블록 한 변 2^mip
    float probeRoughness;
    float probeSampleCount;
    float probeSourceTexelSolidAngle;
    float probeSourceMaxLod;
};

Texture2D<float4> captureHdr : register(t0);
Texture2D<float> captureDepth : register(t1);
RWTexture2DArray<float4> probeRadiance : register(u0);   // 원본 큐브의 이 밉 (z = 면)

static const float kHalfMax = 65504.0f;   // RGBA16F 최대 — 무한대가 평균을 망치지 않게 자름

groupshared float4 gsSum[64];

// origin 부터 count × count 칸의 (색 · 마스크, 마스크) 합
float4 SumBlock(uint2 origin, uint count)
{
    float4 sum = float4(0.0f, 0.0f, 0.0f, 0.0f);
    [loop]
    for (uint y = 0; y < count; ++y)
    {
        [loop]
        for (uint x = 0; x < count; ++x)
        {
            const int3 p = int3(origin + uint2(x, y), 0);
            if (captureDepth.Load(p) >= 1.0f) continue;   // 하늘
            const float3 c = min(captureHdr.Load(p).rgb, kHalfMax);
            sum += float4(max(c, 0.0f), 1.0f);
        }
    }
    return sum;
}

[numthreads(8, 8, 1)]
void CS_ProbeCopy(uint3 id : SV_DispatchThreadID, uint3 group : SV_GroupID, uint3 local : SV_GroupThreadID, uint index : SV_GroupIndex)
{
    // 동기화는 그룹 전체가 같은 길로 갈 때만 쓸 수 있어 return 없이 if / else 로 나눔 (block 은 상수버퍼 값)
    const uint block = max(probeBlock, 1u);
    if (block <= 4)
    {
        if (id.x < probeSize && id.y < probeSize)
        {
            probeRadiance[uint3(id.xy, probeFace)] = SumBlock(id.xy * block, block) / (float)(block * block);
        }
    }
    else
    {
        const uint share = block / 8;   // 스레드 하나가 맡는 칸의 한 변
        gsSum[index] = SumBlock(group.xy * block + local.xy * share, share);
        GroupMemoryBarrierWithGroupSync();
        [unroll]
        for (uint stride = 32; stride > 0; stride >>= 1)
        {
            if (index < stride) gsSum[index] += gsSum[index + stride];
            GroupMemoryBarrierWithGroupSync();
        }
        if (index == 0) probeRadiance[uint3(group.xy, probeFace)] = gsSum[0] / (float)(block * block);
    }
}
