#include "Ssr.hlsli"

// 화면 공간 반사 ① 추적
// (docs/features/puddle-water/puddle-water-plan.html 3.1).
// 원래 해상도 픽셀마다:
//   1. 대상 고르기: 셰이딩 모델 0 (GB4.r), 클리어코트 0 (GB3.b), 거칠기 ≤ 상한 (GB2.a).
//      아니면 a = 0 (큐브맵 반사 그대로)
//   2. 깊이 + invViewProj → 월드 위치 P, GB1 노멀 N,
//      시선 V = 카메라 − P (디퍼드 라이팅과 같은 V), 반사 R = reflect(−V, N)
//   3. P 와 P + R · 길이 를 화면에 투영한 선분을 화면 안으로 자르고, 그 위를 걸음 수만큼 같은 간격으로 진행.
//      장치 깊이 z/w 는 화면 위에서 선형이라 그대로 보간하고,
//      광선·깊이 버퍼 둘 다 뷰 z 로 바꿔 비교 (원근·직교 공통).
//      광선이 표면 뒤로 들어간 걸음 (깊이 차가 0 ~ 두께이거나, 앞 걸음에는 표면 앞이었음) 에서
//      바로 앞 걸음과의 사이를 이진 탐색 5 번으로 좁힘.
//      좁힌 자리의 깊이 차가 두께 안이면 맞음 (아니면 계속 진행)
//   4. 맞은 자리의 hdr 색 (Load 네 번 쌍선형) 을 읽음.
//      신뢰도 = 거칠기 · 카메라 쪽 광선 · 화면 가장자리 · 최대 거리의 마지막 20 % 페이드의 곱
// 지터: 시작 위치를 걸음 한 칸 안에서 interleaved gradient noise 로 밂
// (씨앗은 TAA 가 켜진 뷰만 프레임마다 바뀜, 계획 4.5).
// 디버그 뷰 24 (ssrJitter.z): 색 대신 R = 신뢰도, G = 대상 픽셀, B = 맞은 거리 / 최대 거리 —
// 합성 패스가 덮어써서 보여 줌.
//   t23  깊이
//   t26  GB1 노멀
//   t27  GB2 F0·거칠기
//   t28  GB3 (b = 클리어코트)
//   t32  GB4 (r = 셰이딩 모델)
//   t13  hdr (디퍼드 라이팅·SSS 까지 끝난 값)
//   u0   ssrColor (RGBA16F, 뷰 크기)

Texture2D<float> ssrDepth : register(t23);
Texture2D<float4> ssrGBuffer1 : register(t26);
Texture2D<float4> ssrGBuffer2 : register(t27);
Texture2D<float4> ssrGBuffer3 : register(t28);
Texture2D<float4> ssrGBuffer4 : register(t32);
Texture2D<float4> ssrHdr : register(t13);
RWTexture2D<float4> ssrOut : register(u0);

static const uint kSsrRefineSteps = 5;   // 이진 탐색 횟수

// 화면 좌표 (픽셀, 중심 +0.5) 의 hdr 를 Load 네 번으로 쌍선형 보간 (컴퓨트 레이아웃에 샘플러가 없음)
float3 LoadHdrBilinear(float2 screen)
{
    const int2 maxCoord = int2(screenParams.xy) - 1;
    const float2 p = screen - 0.5f;
    const float2 base = floor(p);
    const float2 t = p - base;
    const int2 c = int2(base);
    const float3 a = ssrHdr.Load(int3(clamp(c, int2(0, 0), maxCoord), 0)).rgb;
    const float3 b = ssrHdr.Load(int3(clamp(c + int2(1, 0), int2(0, 0), maxCoord), 0)).rgb;
    const float3 d = ssrHdr.Load(int3(clamp(c + int2(0, 1), int2(0, 0), maxCoord), 0)).rgb;
    const float3 e = ssrHdr.Load(int3(clamp(c + int2(1, 1), int2(0, 0), maxCoord), 0)).rgb;
    return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y);
}

// 동차 좌표 → 화면 픽셀 좌표 (v 아래로)
float2 ClipToScreen(float4 h)
{
    const float2 ndc = h.xy / h.w;
    return float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f) * screenParams.xy;
}

// 화면 위 매개변수 t (0 = 시작, 1 = 끝) 에서 광선 뷰 z 와 그 픽셀의 깊이 버퍼 뷰 z 의 차
// (양수 = 광선이 표면 뒤). 화면 밖이면 −1.
float RayDepthDelta(float2 s0, float2 s1, float d0, float d1, float t, out float2 screen, out float sceneZ)
{
    screen = lerp(s0, s1, t);
    sceneZ = 0.0f;
    float delta = -1.0f;
    if (all(screen >= 0.0f) && all(screen < screenParams.xy))
    {
        sceneZ = ViewDepthFromDevice(ssrDepth.Load(int3(int2(screen), 0)));
        delta = ViewDepthFromDevice(lerp(d0, d1, t)) - sceneZ;
    }
    return delta;
}

[numthreads(8, 8, 1)]
void CS_SsrTrace(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= (uint2)screenParams.xy)) return;
    const int2 pixel = int2(id.xy);
    const bool debug = ssrJitter.z > 0.5f;

    // ---- 1. 대상 픽셀 ----
    const float depth = ssrDepth.Load(int3(pixel, 0));
    const uint model = (uint)round(ssrGBuffer4.Load(int3(pixel, 0)).r * 255.0f);
    const float clearcoat = ssrGBuffer3.Load(int3(pixel, 0)).b;
    const float roughness = max(ssrGBuffer2.Load(int3(pixel, 0)).a, 0.03f);   // GBuffer.hlsli 의 LoadGBufferSurface 와 같은 하한
    if (depth >= 1.0f || model != 0u || clearcoat > 0.0f || roughness > ssrTrace.w)
    {
        ssrOut[pixel] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    float confidence = 1.0f - saturate((roughness - ssrFade.z) / max(ssrTrace.w - ssrFade.z, 1.0e-4f));

    // ---- 2. 위치·반사 방향 ----
    const float3 P = ReconstructWorldPosition(float2(pixel) + 0.5f, depth);
    const float3 N = DecodeOct(ssrGBuffer1.Load(int3(pixel, 0)).xy);
    const float3 V = SafeNormalize(cameraPosition - P, float3(0.0f, 0.0f, -1.0f));
    const float3 R = reflect(-V, N);
    // 카메라 앞 방향 (뷰 행렬의 세 번째 열).
    // 카메라 쪽으로 오는 광선은 물체 뒷면을 봐야 해서 화면에 없음 → R·앞 −0.1 → −0.5 에서 1 → 0
    const float3 forward = normalize(float3(view[0][2], view[1][2], view[2][2]));
    confidence *= saturate((dot(R, forward) + 0.5f) / 0.4f);

    // ---- 3. 화면 위 선분 ----
    // 원근: 광선 끝이 근평면 뒤로 가지 않게 길이를 자름 (뷰 z 가 near 의 1.01 배 아래로 내려가기 전까지)
    float rayLength = ssrTrace.y;
    const float startZ = mul(float4(P, 1.0f), view).z;
    const float slopeZ = mul(float4(R, 0.0f), view).z;
    if (proj[2][3] > 0.5f && slopeZ < 0.0f)
    {
        rayLength = min(rayLength, (startZ - clusterParams.z * 1.01f) / -slopeZ);
    }
    float4 result = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float hitFraction = 0.0f;   // 맞은 거리 / 최대 거리 (디버그 뷰 24 의 B)
    if (confidence > 0.0f && rayLength > 0.0f)
    {
        const float4 h0 = mul(float4(P, 1.0f), viewProj);
        const float4 h1 = mul(float4(P + R * rayLength, 1.0f), viewProj);
        const float2 s0 = ClipToScreen(h0);
        float2 s1 = ClipToScreen(h1);
        const float d0 = h0.z / h0.w;
        float d1 = h1.z / h1.w;
        // 화면 밖으로 나가는 부분을 잘라 걸음을 화면 안에 씀 (장치 깊이와 1/w 는 화면 위에서 선형이라 같은 비율로 자름)
        float clipT = 1.0f;
        const float2 delta = s1 - s0;
        [unroll]
        for (uint axis = 0; axis < 2; ++axis)
        {
            if (abs(delta[axis]) > 1.0e-4f)
            {
                const float bound = delta[axis] > 0.0f ? screenParams[axis] - 0.5f : 0.5f;
                const float t = (bound - s0[axis]) / delta[axis];
                if (t < clipT) clipT = max(t, 0.0f);
            }
        }
        const float k0 = 1.0f / h0.w;
        const float k1 = 1.0f / h1.w;
        const float kClip = lerp(k0, k1, clipT);
        s1 = lerp(s0, s1, clipT);
        d1 = lerp(d0, d1, clipT);
        const float lengthPixels = length(s1 - s0);
        if (lengthPixels >= 2.0f)
        {
            // 시작은 2 픽셀 떨어진 곳부터 (자기 면에 맞지 않게). 지터는 걸음 한 칸 안
            const uint steps = (uint)ssrTrace.x;
            const float tMin = 2.0f / lengthPixels;
            const float stepT = (1.0f - tMin) / float(steps);
            const float2 noisePixel = float2(pixel) + 5.588238f * ssrJitter.x;
            const float jitter = ssrJitter.y > 0.5f ? frac(52.9829189f * frac(dot(noisePixel, float2(0.06711056f, 0.00583715f)))) : 0.5f;

            // 후보: 이번 걸음에서 광선이 표면 뒤로 들어감
            // (뒤로 0 ~ 두께, 또는 앞 걸음에는 앞이었음 — 걸음이 길어 한 걸음에 두께보다 깊이 넘어간 경우).
            // 후보마다 이진 탐색으로 넘는 곳을 좁힌 뒤, 그 자리의 깊이 차가 두께 안일 때만 맞음 —
            // 얇은 물체 뒤로 지나간 광선 (깊이가 끊긴 곳) 은 좁혀도 차가 줄지 않아 버리고 계속 진행함.
            float prevT = 0.0f;
            float prevDiff = -1.0f;
            float hitT = -1.0f;
            float lo = 0.0f;
            float hi = 0.0f;
            for (uint i = 0; i < steps && hitT < 0.0f; ++i)
            {
                const float t = tMin + (float(i) + jitter) * stepT;
                float2 screen;
                float sceneZ;
                const float diff = RayDepthDelta(s0, s1, d0, d1, t, screen, sceneZ);
                // 두께: 먼 곳은 깊이 정밀도·걸음 간격이 거칠어 뷰 거리에 비례해 키움 (ssrFade.w 부터)
                const float thickness = ssrTrace.z * (ssrFade.w > 0.0f ? max(1.0f, sceneZ / ssrFade.w) : 1.0f);
                if (diff > 0.0f && (diff < thickness || prevDiff <= 0.0f))
                {
                    lo = prevT;
                    hi = t;
                    [unroll]
                    for (uint r = 0; r < kSsrRefineSteps; ++r)
                    {
                        const float mid = 0.5f * (lo + hi);
                        float2 midScreen;
                        float midSceneZ;
                        if (RayDepthDelta(s0, s1, d0, d1, mid, midScreen, midSceneZ) > 0.0f)
                        {
                            hi = mid;
                        }
                        else
                        {
                            lo = mid;
                        }
                    }
                    float2 hiScreen;
                    float hiSceneZ;
                    if (RayDepthDelta(s0, s1, d0, d1, hi, hiScreen, hiSceneZ) < thickness)
                    {
                        hitT = hi;
                    }
                }
                prevT = t;
                prevDiff = diff;
            }
            if (hitT >= 0.0f)
            {
                const float2 hitScreen = lerp(s0, s1, hi);
                // 월드 거리: 1/w 는 화면 위에서 선형, w 는 광선 위에서 선형 → 광선 매개변수 u = (w − w0) / (w1 − w0)
                const float kHit = lerp(k0, kClip, hi);
                const float wHit = 1.0f / kHit;
                const float u = abs(h1.w - h0.w) > 1.0e-5f ? saturate((wHit - h0.w) / (h1.w - h0.w)) : hi * clipT;
                hitFraction = u * rayLength / ssrTrace.y;
                // 가장자리 페이드 (화면 몫), 최대 거리의 마지막 20 %
                const float2 uv = hitScreen * screenParams.zw;
                const float2 edge = min(uv, 1.0f - uv);
                const float edgeFade = ssrFade.y > 0.0f ? saturate(min(edge.x, edge.y) / ssrFade.y) : 1.0f;
                const float distanceFade = saturate((1.0f - hitFraction) / 0.2f);
                result = float4(LoadHdrBilinear(hitScreen), confidence * edgeFade * distanceFade);
            }
        }
    }

    ssrOut[pixel] = debug ? float4(result.a, 1.0f, hitFraction, 1.0f) : result;
}
