#include "Tsr.hlsli"

// TSR 누적 (출력 크기, 8×8). docs/features/tsr/tsr-plan.html. 옛 TAA (TaaPixelShader.hlsl PS_Taa) 를 출력 해상도로 옮기고
// FSR2 의 잠금·깊이 거절·반응 마스크를 더함. 출력 픽셀마다:
//   (1) 이번 프레임: 표본이 가장 가까운 렌더 픽셀 ri 둘레 3×3 → YCoCg 평균·표준편차·최소·최대, 재구성 필터 (가우시안 × 1/(1+Y)),
//       표본 신뢰도 (가장 가까운 표본까지 출력 픽셀 거리의 가우시안), 가장 가까운 깊이와 그 속도 (팽창)
//   (2) 깊이 거절 (FSR2 ComputeDepthClip): ri 의 지난 자리에서 재구성 깊이 (준비 패스) 가 이번 깊이보다 필요한 간격 이상 가까우면
//       지난 프레임에 그 자리를 다른 것이 가렸던 것 → 히스토리를 버리는 정도 depthClip (0~1)
//   (3) 잠금 (FSR2 lock): 가는 선·점 (ComputeThinFeatureConfidence 의 능선 판정) 이면 새 잠금. 수명이 1 을 넘는 잠금은 히스토리를
//       이웃 상자로 자르는 것을 그만큼 풂 (lockContribution). 거친 밝기가 10 % 넘게 바뀌면·깊이 거절·반응 마스크면 풂
//   (4) 히스토리 Catmull-Rom → 상자 자르기 (정지 + 업스케일이면 상자를 넓히고 이웃 최소·최대로 묶음) → 잠금만큼 원래 값으로
//   (5) 이번 프레임 비중 α = 속도 비중 × 표본 신뢰도 / 평균 신뢰도, 깜빡임 f 면 절반까지 줄이고, 반응·깊이 거절만큼 1 쪽으로
//   (6) 1/(1+Y) 무게로 섞음 → 히스토리 (u0) · 출력 hdr (u2). 메타 (u1) = (±깜빡임, 잠금 수명, 잠금 밝기, 0)
Texture2D<float4> tsrHistory : register(t24);
Texture2D<float4> tsrMetaPrev : register(t0);
Texture2D<uint> tsrReconDepth : register(t1);
Texture2D<float> tsrLockLuma : register(t2);
Texture2D<float> tsrCoarseLuma : register(t3);
Texture2D<float> tsrReactive : register(t4);
SamplerState tsrLinear : register(s6);
RWTexture2D<float4> tsrHistoryOut : register(u0);
RWTexture2D<float4> tsrMetaOut : register(u1);
RWTexture2D<float4> tsrOutput : register(u2);

static const float kSampleWeightScale = 2.29f;      // exp(−2.29 d²): Blackman-Harris 근사 (옛 TAA 재구성 필터와 같음)
static const float kAverageSampleWeight = 0.70f;    // 배율 1 에서 지터가 고를 때 표본 신뢰도의 평균 (∫ exp(−2.29 x²), 축마다 0.839)
// 깜빡임 감지 (옛 TAA 와 같은 값, taa-flicker-detection-plan 4.3)
static const float kFlickerStillSpeed = 0.25f;
static const float kFlickerThreshold = 0.02f;
static const float kFlickerRise = 0.25f;
static const float kFlickerDecay = 0.9f;
static const float kFlickerAlphaScale = 0.5f;

// Catmull-Rom 5탭 (옛 TAA SampleHistoryCatmullRom 과 같음, 출력 크기)
float3 SampleHistoryCatmullRom(float2 uv)
{
    const float2 size = tsrSize.zw;
    const float2 inv = 1.0f / size;
    const float2 samplePos = uv * size;
    const float2 texPos1 = floor(samplePos - 0.5f) + 0.5f;
    const float2 f = samplePos - texPos1;
    const float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
    const float2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
    const float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    const float2 w3 = f * f * (-0.5f + 0.5f * f);
    const float2 w12 = w1 + w2;
    const float2 texPos0 = (texPos1 - 1.0f) * inv;
    const float2 texPos3 = (texPos1 + 2.0f) * inv;
    const float2 texPos12 = (texPos1 + w2 / w12) * inv;
    float3 sum = 0.0f;
    sum += tsrHistory.SampleLevel(tsrLinear, float2(texPos12.x, texPos0.y), 0).rgb * (w12.x * w0.y);
    sum += tsrHistory.SampleLevel(tsrLinear, float2(texPos0.x, texPos12.y), 0).rgb * (w0.x * w12.y);
    sum += tsrHistory.SampleLevel(tsrLinear, float2(texPos12.x, texPos12.y), 0).rgb * (w12.x * w12.y);
    sum += tsrHistory.SampleLevel(tsrLinear, float2(texPos3.x, texPos12.y), 0).rgb * (w3.x * w12.y);
    sum += tsrHistory.SampleLevel(tsrLinear, float2(texPos12.x, texPos3.y), 0).rgb * (w12.x * w3.y);
    const float weight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / weight, 0.0f);
}

// FSR2 ComputeThinFeatureConfidence: 가운데가 "비슷하지 않은" 이웃 (밝기 비 ≥ 1.05) 의 최소·최대 밖에 있고 (능선),
// 가운데를 포함한 2×2 네 묶음 중 어느 것도 모두 비슷하지 않으면 (넓은 면이 아님) 가는 선·점
bool IsThinFeature(int2 pixel)
{
    const int2 rmax = TsrRenderMax();
    const float nucleus = tsrLockLuma.Load(int3(pixel, 0));
    float dissimilarMin = 3.4e38f;
    float dissimilarMax = 0.0f;
    uint mask = 1u << 4;
    uint index = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x, ++index)
        {
            if (x == 0 && y == 0) continue;
            const float luma = tsrLockLuma.Load(int3(clamp(pixel + int2(x, y), int2(0, 0), rmax), 0));
            const float difference = max(luma, nucleus) / min(luma, nucleus);
            if (difference > 0.0f && difference < 1.05f)
            {
                mask |= 1u << index;
            }
            else
            {
                dissimilarMin = min(dissimilarMin, luma);
                dissimilarMax = max(dissimilarMax, luma);
            }
        }
    }
    if (!(nucleus > dissimilarMax || nucleus < dissimilarMin)) return false;
    const uint rejection[4] = { (1u << 0) | (1u << 1) | (1u << 3) | (1u << 4), (1u << 1) | (1u << 2) | (1u << 4) | (1u << 5),
                                (1u << 3) | (1u << 4) | (1u << 6) | (1u << 7), (1u << 4) | (1u << 5) | (1u << 7) | (1u << 8) };
    [unroll] for (int i = 0; i < 4; ++i)
    {
        if ((mask & rejection[i]) == rejection[i]) return false;
    }
    return true;
}

float MinDividedByMax(float a, float b)
{
    const float m = max(a, b);
    return m > 0.0f ? min(a, b) / m : 0.0f;
}

// FSR2 ComputeDepthClip (ffx_fsr2_depth_clip.h). prevUv = 렌더 픽셀 ri 표본의 지난 자리, currentDepth = 팽창 깊이 (장치 값)
float ComputeDepthClip(float2 prevUv, float currentDepth)
{
    const int2 size = int2(tsrSize.xy);
    const float currentZ = TsrViewDepth(currentDepth);
    const float2 pos = prevUv * tsrSize.xy - 0.5f;
    const int2 base = int2(floor(pos));
    const float2 f = pos - float2(base);
    const float weights[4] = { (1.0f - f.x) * (1.0f - f.y), f.x * (1.0f - f.y), (1.0f - f.x) * f.y, f.x * f.y };
    const int2 offsets[4] = { int2(0, 0), int2(1, 0), int2(0, 1), int2(1, 1) };
    // 필요한 깊이 간격 = Ksep · Kfov · |렌더 크기| · 깊이. Kfov = 화면 모서리 방향 길이 / 가운데 방향 길이 (원근 행렬의 1/P00·1/P11 로)
    const float kfov = sqrt(1.0f + 1.0f / (proj[0][0] * proj[0][0]) + 1.0f / (proj[1][1] * proj[1][1]));
    const float diagonal = length(tsrSize.xy);
    const float power = lerp(1.0f, 3.0f, saturate(diagonal / length(float2(1920.0f, 1080.0f))));
    float depthSum = 0.0f;
    float weightSum = 0.0f;
    [unroll] for (int i = 0; i < 4; ++i)
    {
        const int2 q = base + offsets[i];
        if (weights[i] > 0.01f && all(q >= 0) && all(q < size))
        {
            const float prevZ = TsrViewDepth(asfloat(tsrReconDepth.Load(int3(q, 0))));
            const float diff = currentZ - prevZ;
            if (diff > 0.0f)
            {
                const float required = 1.37e-5f * kfov * diagonal * currentZ;
                depthSum += pow(saturate(required / diff), power) * weights[i];
                weightSum += weights[i];
            }
        }
    }
    return weightSum > 0.0f ? saturate(1.0f - depthSum / weightSum) : 0.0f;
}

// 상자 [lo, hi] 가운데 쪽으로 끌어당겨 상자 안에 넣음 (옛 TAA ClipTowardCenter)
float3 ClipToBox(float3 history, float3 lo, float3 hi)
{
    const float3 center = 0.5f * (lo + hi);
    const float3 extent = max(0.5f * (hi - lo), 1e-5f);
    const float3 offset = history - center;
    const float3 units = abs(offset / extent);
    const float largest = max(units.x, max(units.y, units.z));
    return largest > 1.0f ? center + offset / largest : history;
}

[numthreads(8, 8, 1)]
void CS_TsrAccumulate(uint3 id : SV_DispatchThreadID)
{
    const int2 o = int2(id.xy);
    const float2 outSize = tsrSize.zw;
    if (any(o >= int2(outSize))) return;
    const float2 renderSize = tsrSize.xy;
    const int2 rmax = TsrRenderMax();
    const float2 ratio = outSize / renderSize;   // 1 이상 (업스케일 배율)
    const bool upscaling = ratio.x * ratio.y > 1.001f;
    const float2 uv = (float2(o) + 0.5f) / outSize;
    const float2 shift = tsrJitter.xy;
    const float2 u = uv * renderSize;
    const int2 ri = clamp(int2(floor(u + shift)), int2(0, 0), rmax);

    // (1) 이번 프레임 3×3
    const float filterWidth = max(tsrExtra.y, 0.5f);
    float3 m1 = 0.0f, m2 = 0.0f;
    float3 boxMin = 1e9f, boxMax = -1e9f;
    float3 filtered = 0.0f;
    float filterWeight = 0.0f;
    float sampleWeight = 0.0f;
    float3 center = 0.0f;
    float closest = 1.0f;
    int2 closestPixel = ri;
    float reactive = 0.0f;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            const int2 q = clamp(ri + int2(x, y), int2(0, 0), rmax);
            const float3 c = TsrRgbToYCoCg(max(tsrColor.Load(int3(q, 0)).rgb, 0.0f));
            m1 += c;
            m2 += c * c;
            boxMin = min(boxMin, c);
            boxMax = max(boxMax, c);
            const float2 d = (float2(ri + int2(x, y)) + 0.5f - shift) - u;   // 표본 → 이 출력 픽셀 가운데 (렌더 픽셀)
            const float w = exp(-kSampleWeightScale * dot(d, d) / (filterWidth * filterWidth)) / (1.0f + max(c.x, 0.0f));
            filtered += c * w;
            filterWeight += w;
            const float2 dOut = d * ratio;
            sampleWeight = max(sampleWeight, exp(-kSampleWeightScale * dot(dOut, dOut)));
            if (x == 0 && y == 0) center = c;
            const float depth = tsrDepth.Load(int3(q, 0));
            if (depth < closest)
            {
                closest = depth;
                closestPixel = q;
            }
            if (tsrOptions.z > 0.0f)
            {
                reactive = max(reactive, tsrReactive.Load(int3(q, 0)));
            }
        }
    }
    const float3 mean = m1 / 9.0f;
    const float3 sigma = sqrt(max(m2 / 9.0f - mean * mean, 0.0f));
    filtered /= max(filterWeight, 1e-6f);

    const float2 velocity = tsrVelocity.Load(int3(closestPixel, 0));
    const float2 prevUv = uv - velocity;
    const float speed = length(velocity * outSize);   // 출력 픽셀/프레임
    const bool historyValid = tsrJitter.w > 0.5f && all(prevUv >= 0.0f) && all(prevUv <= 1.0f);

    // (2) 깊이 거절: ri 표본 자리 기준 (FSR2 는 렌더 해상도에서 구함)
    float depthClip = 0.0f;
    if (historyValid && tsrOptions.y > 0.5f && clusterParams.y > 0.5f)
    {
        const float2 clipVelocity = length(velocity * outSize) > 0.01f ? velocity : float2(0.0f, 0.0f);
        depthClip = ComputeDepthClip((float2(ri) + 0.5f) / renderSize - clipVelocity, closest);
    }

    // 지난 메타 (가장 가까운 픽셀 — ±f 와 수명은 거르면 섞임)
    float4 meta = 0.0f;
    if (historyValid)
    {
        meta = tsrMetaPrev.Load(int3(clamp(int2(prevUv * outSize), int2(0, 0), int2(outSize) - 1), 0));
        // 잠금 수명·밝기는 2×2 쌍선형 (FSR2 SampleLockStatus). 밝기는 수명이 있는 칸만 무게로 (0 = 없음이 섞이지 않게)
        const float2 pos = prevUv * outSize - 0.5f;
        const int2 base = int2(floor(pos));
        const float2 fr = pos - float2(base);
        float life = 0.0f, lumaSum = 0.0f, lumaW = 0.0f, lifeMax = 0.0f, lumaAtMax = 0.0f;
        [unroll] for (int k = 0; k < 4; ++k)
        {
            const int2 q = clamp(base + int2(k & 1, k >> 1), int2(0, 0), int2(outSize) - 1);
            const float w = ((k & 1) ? fr.x : 1.0f - fr.x) * ((k >> 1) ? fr.y : 1.0f - fr.y);
            const float4 m = tsrMetaPrev.Load(int3(q, 0));
            life += w * m.y;
            if (m.y > 0.0f) { lumaSum += w * m.z; lumaW += w; }
            if (w > 0.0f && m.y > lifeMax) { lifeMax = m.y; lumaAtMax = m.z; }
        }
        meta.y = lifeMax; meta.z = lumaAtMax;
    }

    // (3) 잠금
    float lockLife = meta.y;
    float lockLuma = meta.z;
    float lockContribution = 0.0f;
    float reactiveFactor = reactive;
    if (tsrOptions.x > 0.5f)
    {
        // 새 잠금은 ri 의 표본이 이 출력 픽셀 안에 떨어질 때만 (FSR2 StoreNewLocks(ComputeHrPosFromLrPos))
        const float2 samplePos = (float2(ri) + 0.5f - shift) * ratio;
        const bool newLock = all(int2(floor(samplePos)) == o) && IsThinFeature(ri);
        const float shadingLuma = pow(max(tsrCoarseLuma.SampleLevel(tsrLinear, uv, 0), 0.0f), 1.0f / 6.0f);
        if (lockLuma == 0.0f) lockLuma = shadingLuma;
        const float lumaDiff = 1.0f - MinDividedByMax(lockLuma, shadingLuma);
        if (newLock)
        {
            lockLuma = shadingLuma;
            lockLife = lockLife != 0.0f ? 2.0f : 1.0f;
        }
        else if (lockLife <= 1.0f)
        {
            lockLuma = lerp(lockLuma, shadingLuma, 0.5f);
        }
        else if (lumaDiff > 0.1f && !upscaling)
        {
            lockLife = 0.0f;
        }
        // 업스케일이면 밝기 변화로 풀지 않음: 렌더 8×8 묶음 밝기가 지터 위상마다 가는 선이 걸리고 빠지는 것만으로 10 % 넘게 바뀌어
        // lock 이 군데군데 풀리고 선이 구슬처럼 끊김 (docs/features/tsr/tsr-record.html 5장). 반응 마스크·깊이 거절로는 계속 풂
        if (!upscaling)
        {
            reactiveFactor = max(reactiveFactor, saturate((lumaDiff - 0.1f) * 10.0f));
        }
        lockLife *= 1.0f - reactiveFactor;
        lockLife *= depthClip < 0.1f ? 1.0f : 0.0f;
        lockContribution = saturate(saturate((lockLife - 1.0f) * 4.0f) * MinDividedByMax(lockLuma, shadingLuma));
    }
    else
    {
        lockLife = 0.0f;
        lockLuma = 0.0f;
    }

    float3 result;
    float flickerOut = 0.0f;
    float3 current = upscaling ? filtered : center;
    if (!historyValid)
    {
        result = current;
    }
    else
    {
        // (4) 히스토리 + 깜빡임 감지 (옛 TAA 와 같음. 업스케일이면 표본 하나 대신 재구성한 색으로 판정)
        const float3 historyRaw = TsrRgbToYCoCg(SampleHistoryCatmullRom(prevUv));
        if (tsrFeedback.w > 0.5f)
        {
            const float prev = meta.x;
            float f = saturate(abs(prev));
            float side = prev >= 0.0f ? 1.0f : -1.0f;
            const float3 detect = upscaling ? filtered : center;
            const float d = log2(1.0f + max(detect.x, 0.0f)) - log2(1.0f + max(historyRaw.x, 0.0f));
            if (speed > kFlickerStillSpeed)
            {
                f *= 0.5f;
            }
            else if (abs(d) > kFlickerThreshold)
            {
                const float s = d >= 0.0f ? 1.0f : -1.0f;
                f = s != side ? min(f + kFlickerRise, 1.0f) : f * kFlickerDecay;
                side = s;
            }
            else
            {
                f *= kFlickerDecay;
            }
            flickerOut = side * f;
        }
        if (!upscaling && tsrExtra.y > 0.0f)
        {
            current = lerp(center, filtered, max(abs(flickerOut), tsrExtra.z));
        }

        // 상자: 정지 + 업스케일이면 넓히고 (FSR2 RectifyHistory 의 fScaleFactorInfluence, 최대 20) 이웃 최소·최대로 묶음.
        // 깜빡이는 픽셀은 옛 TAA 처럼 γ 만큼 더 넓힘 (γ = lerp(1, γmax, f)). 배율 1 은 옛 TAA 와 같은 mean ± σγ (최소·최대로 묶지 않음)
        const float influence = min(20.0f, pow(ratio.x * ratio.y, 3.0f));
        const float gamma = lerp(1.0f, max(tsrExtra.w, 1.0f), abs(flickerOut));
        const float boxScale = lerp(influence, 1.0f, max(depthClip, saturate(speed / 20.0f))) * gamma;
        float3 lo = mean - sigma * boxScale;
        float3 hi = mean + sigma * boxScale;
        if (upscaling)
        {
            lo = max(lo, boxMin);
            hi = min(hi, boxMax);
        }
        const float3 clipped = ClipToBox(historyRaw, lo, hi);
        // 잠금만큼 자르기를 풂 (FSR2: lerp(자른 값, 원래 값, 잠금 × (1 − √반응)))
        const float3 history = lerp(clipped, historyRaw, saturate(lockContribution * (1.0f - sqrt(reactive))));

        // (5) 이번 프레임 비중
        float alpha = tsrFeedback.x;
        if (tsrFeedback.y > 0.0f)
        {
            alpha = lerp(tsrFeedback.x, tsrFeedback.z, saturate(speed / tsrFeedback.y));
        }
        alpha = lerp(alpha, tsrFeedback.x, lockContribution);   // 잠금 픽셀은 움직여도 정지 비중
        alpha = min(1.0f, alpha * sampleWeight / kAverageSampleWeight);
        alpha *= 1.0f - kFlickerAlphaScale * abs(flickerOut);
        alpha = lerp(alpha, 1.0f, saturate(max(reactiveFactor, depthClip)));

        // (6) 밝기 역가중 섞기
        const float wCurrent = alpha / (1.0f + max(current.x, 0.0f));
        const float wHistory = (1.0f - alpha) / (1.0f + max(history.x, 0.0f));
        result = (current * wCurrent + history * wHistory) / max(wCurrent + wHistory, 1e-6f);
    }

    // 잠금 수명: 다음 프레임 자리가 화면 밖이면 풂, 아니면 받은 표본 몫만큼 줄임 (FSR2 FinalizeLockStatus: 위상 한 바퀴에 평균 1)
    const float2 nextUv = uv + velocity;
    if (any(nextUv < 0.0f) || any(nextUv > 1.0f))
    {
        lockLife = 0.0f;
    }
    else
    {
        lockLife = max(0.0f, lockLife - sampleWeight / (max(tsrJitter.z, 1.0f) * kAverageSampleWeight));
    }

    const float3 rgb = max(TsrYCoCgToRgb(result), 0.0f);
    tsrHistoryOut[o] = float4(rgb, 1.0f);
    tsrMetaOut[o] = float4(flickerOut, lockLife, lockLuma, 0.0f);

    // 디버그 표시: 회색 결과 위에 빨강 (1 잠금 기여, 2 깊이 거절, 3 반응, 4 깜빡임 |f|)
    float3 shown = rgb;
    const int debugMode = int(tsrOptions.w + 0.5f);
    if (debugMode > 0)
    {
        const float value = debugMode == 1 ? lockContribution : debugMode == 2 ? depthClip : debugMode == 3 ? reactiveFactor : abs(flickerOut);
        const float grey = 0.3f * dot(rgb, float3(0.2126f, 0.7152f, 0.0722f)) / (1.0f + dot(rgb, float3(0.2126f, 0.7152f, 0.0722f)));
        shown = float3(grey + value, grey, grey);
    }
    tsrOutput[o] = float4(shown, 1.0f);
}
