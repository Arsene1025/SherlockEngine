#include "Temporal.hlsli"

// TAA 리졸브 (3단계).
// (docs/features/velocity-motionblur-taa/velocity-motionblur-taa-plan.html)
// 입력 = 시간 셋 (t13 hdr = 지터된 이번 프레임, t23 깊이, t7 속도, t24 지난 결과), 출력 = 이번 히스토리.
// 순서:
//   (1)  α ≥ 1 이거나 히스토리가 없으면 (temporalParams.z = 0) 이번 색 그대로 —
//        배관 검증이 비트 단위로 같도록 맨 앞에서 끝냄
//   (2)  속도 팽창: 3×3 중 가장 가까운 픽셀의 속도 —
//        물체 가장자리 픽셀이 배경 속도를 따라가 끌리지 않게 함
//   (3)  지난 위치 = uv − 속도. 화면 밖이면 이번 색
//   (4)  히스토리를 Catmull-Rom 5탭으로 읽음 (쌍선형보다 덜 흐림)
//   (5)  이번 프레임 3×3 이웃의 YCoCg 평균 μ·표준편차 σ 상자 [μ − γσ, μ + γσ] 쪽으로
//        히스토리를 자름 (가려졌다 드러난 곳의 잔상 제거)
//   (6)  이번 프레임 비중 α 를 정하고 1 / (1 + 밝기) 가중치로 섞음 (Karis 2014) —
//        아주 밝은 픽셀 하나가 평균을 끌어올려 깜빡이는 것을 막음.
//        α 는 고정이거나, 속도 비중이 켜졌으면 (2) 의 팽창 속도 (픽셀/프레임) 로
//        정지 비중 → 빠른 비중 사이를 선형으로 고름
//        (docs/features/taa-adaptive/taa-velocity-feedback-plan.html).
//        정지 화면은 오래 평균해 먼 곳 반짝임을 줄이고 움직이는 곳은 잔상을 줄임.
//
//   깜빡임 감지  (docs/features/taa-adaptive/taa-flicker-detection-plan.html):
//                정지 픽셀의 밝기가 히스토리 위아래로 오르내리면 (지터 깜빡임)
//                깜빡임 값 f (0..1) 를 올리고, (5) 의 클립 상자를 γ = 1 → γmax 로 넓혀
//                히스토리를 덜 잘라 내며, (6) 의 α 를 최대 절반으로 줄임.
//                한쪽으로 바뀌고 머무는 변화는 f 를 내림.
//                f 와 지난 차의 부호(위 +, 아래 −)를 히스토리 알파에 ±f 로 저장
//                (히스토리 → hdr 복사는 알파를 1 로 덮어 뒤 효과에 새지 않음).
//                감지를 끄거나 히스토리가 없는 프레임은 알파 0.
//   재구성 필터  (taa-flicker-detection-plan.html 11장):
//                3×3 이웃을 지터만큼 옮긴 자리에서 Blackman-Harris 근사 가우시안
//                exp(−2.29 d² / 폭²) 과 1 / (1 + Y) 가중치로 다시 모은 색 —
//                픽셀보다 가는 선이 지터 위상마다 들어왔다 빠졌다 하는 흔들림을 줄임
//                (UE4 TAA 의 필터와 같은 생각).
//                max(깜빡임 f, 최소 섞기) 만큼 섞음 —
//                기본 최소 0 은 깜빡이는 픽셀에만, 1 은 모든 픽셀에 (11장).
//                클립 통계와 깜빡임 판정은 원본 그대로.
//
// b4 PostParams 칸:
//   blur.x   = 고정 α 또는 정지 α
//   blur.y   = 0 이면 고정 / 아니면 빠른 α 에 닿는 속도 (픽셀/프레임)
//   blur.z   = 빠른 α
//   blur.w   = 깜빡임 감지 γmax (0 = 끔)
//   bloom.x  = 재구성 필터 폭 (픽셀, 0 = 끔)
//   bloom.y  = 필터 최소 섞기 (0~1)

static const float kClipGamma = 1.0f;
// 깜빡임 감지 상수 (계획 4.3 의 시작값)
static const float kFlickerStillSpeed = 0.25f;   // 픽셀/프레임. 이 아래만 정지로 보고 감지
static const float kFlickerThreshold = 0.02f;    // log2(1 + Y) 차. 이보다 작은 차는 잡음으로 보고 무시
static const float kFlickerRise = 0.25f;         // 방향이 바뀔 때마다 더함 (네 번이면 1)
static const float kFlickerDecay = 0.9f;         // 조용하거나 한 방향일 때 곱함 (약 7 프레임에 반)
static const float kFlickerAlphaScale = 0.5f;    // f = 1 이면 이번 프레임 비중 α 를 이만큼 줄임 (계획에 없던 것 — 상자만 넓히면 α 만큼 들어오는
                                                 // 지터 흔들림이 남음. PuddleWater 정지 깜빡임 0.253 → 0.199, 비 줄기·바닥 세부 −6~8 %)

float3 RgbToYCoCg(float3 c)
{
    return float3(dot(c, float3(0.25f, 0.5f, 0.25f)), dot(c, float3(0.5f, 0.0f, -0.5f)), dot(c, float3(-0.25f, 0.5f, -0.25f)));
}

float3 YCoCgToRgb(float3 c)
{
    const float t = c.x - c.z;
    return float3(t + c.y, c.x + c.z, t - c.y);
}

float3 LoadCurrent(int2 pixel)
{
    return postInput.Load(int3(clamp(pixel, int2(0, 0), int2(screenParams.xy) - 1), 0)).rgb;
}

// Catmull-Rom 을 쌍선형 샘플 5 번으로 (가운데 2×2 를 한 번에 읽고 네 모서리 탭은 무게가 작아 뺌).
// 음수 로브 때문에 음수가 나올 수 있어 0 에서 자름.
float3 SampleHistoryCatmullRom(float2 uv)
{
    const float2 samplePos = uv * screenParams.xy;
    const float2 texPos1 = floor(samplePos - 0.5f) + 0.5f;
    const float2 f = samplePos - texPos1;
    const float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
    const float2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
    const float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    const float2 w3 = f * f * (-0.5f + 0.5f * f);
    const float2 w12 = w1 + w2;
    const float2 texPos0 = (texPos1 - 1.0f) * screenParams.zw;
    const float2 texPos3 = (texPos1 + 2.0f) * screenParams.zw;
    const float2 texPos12 = (texPos1 + w2 / w12) * screenParams.zw;

    float3 sum = 0.0f;
    sum += historyTexture.SampleLevel(postSampler, float2(texPos12.x, texPos0.y), 0).rgb * (w12.x * w0.y);
    sum += historyTexture.SampleLevel(postSampler, float2(texPos0.x, texPos12.y), 0).rgb * (w0.x * w12.y);
    sum += historyTexture.SampleLevel(postSampler, float2(texPos12.x, texPos12.y), 0).rgb * (w12.x * w12.y);
    sum += historyTexture.SampleLevel(postSampler, float2(texPos3.x, texPos12.y), 0).rgb * (w3.x * w12.y);
    sum += historyTexture.SampleLevel(postSampler, float2(texPos12.x, texPos3.y), 0).rgb * (w12.x * w3.y);
    const float weight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return max(sum / weight, 0.0f);
}

// 히스토리를 상자 가운데 쪽으로 끌어당겨 상자 안에 넣음
// (축마다 자르는 것보다 색이 덜 틀어짐 — Playdead INSIDE 의 방식).
float3 ClipTowardCenter(float3 history, float3 center, float3 extent)
{
    const float3 offset = history - center;
    const float3 units = abs(offset / max(extent, 1e-5f));
    const float largest = max(units.x, max(units.y, units.z));
    return largest > 1.0f ? center + offset / largest : history;
}

float4 PS_Taa(float4 position : SV_POSITION) : SV_TARGET
{
    const int2 pixel = int2(position.xy);
    const float3 current = LoadCurrent(pixel);
    const bool velocityFeedback = postBlur.y > 0.0f;
    const bool noBlend = postBlur.x >= 1.0f && (!velocityFeedback || postBlur.z >= 1.0f);
    if (noBlend || temporalParams.z < 0.5f) return float4(current, 0.0f);   // (1) 알파 0 = 깜빡임 없음에서 시작

    // (2) 속도 팽창 (표준 Z: 작은 깊이가 가까움)
    float closestDepth = 1.0f;
    int2 closestPixel = pixel;
    [unroll] for (int dy = -1; dy <= 1; ++dy)
    {
        [unroll] for (int dx = -1; dx <= 1; ++dx)
        {
            const int2 p = pixel + int2(dx, dy);
            const float d = LoadDeviceDepth(p);
            if (d < closestDepth) { closestDepth = d; closestPixel = p; }
        }
    }
    const int2 velocityPixel = clamp(closestPixel, int2(0, 0), int2(screenParams.xy) - 1);
    const float2 velocity = velocityTexture.Load(int3(velocityPixel, 0));

    // (3) 지난 프레임에 이 표면이 있던 곳
    const float2 prevUv = position.xy * screenParams.zw - velocity;
    if (any(prevUv < 0.0f) || any(prevUv > 1.0f)) return float4(current, 0.0f);

    // (5) 이웃 통계 (YCoCg: 밝기와 색을 나눠 상자가 덜 길쭉함) + 재구성 필터.
    // 지터는 투영을 NDC 에서 (jx, jy) 옮기므로 화면의 내용이 픽셀 단위 (jx · W / 2, −jy · H / 2) 만큼 밀림.
    // 이웃 (x, y) 의 표본은 지터 없는 화면에서 이 픽셀 중심으로부터 (x, y) − 밀림 거리에 있음.
    const float filterWidth = postBloom.x;
    const float2 jitterShift = float2(temporalParams.x, -temporalParams.y) * 0.5f * screenParams.xy;   // 부호를 뒤집으면 깜빡임이 늘어남 (11장)
    float3 m1 = 0.0f, m2 = 0.0f;
    float3 filtered = 0.0f;
    float filterWeight = 0.0f;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            const float3 c = RgbToYCoCg(LoadCurrent(pixel + int2(x, y)));
            m1 += c;
            m2 += c * c;
            const float2 d = float2(x, y) - jitterShift;
            const float w = exp(-2.29f * dot(d, d) / max(filterWidth * filterWidth, 1e-4f)) / (1.0f + max(c.x, 0.0f));
            filtered += c * w;
            filterWeight += w;
        }
    }
    const float3 mean = m1 / 9.0f;
    const float3 sigma = sqrt(max(m2 / 9.0f - mean * mean, 0.0f));

    // (4) 히스토리 (자르기 전)
    const float3 historyRaw = RgbToYCoCg(SampleHistoryCatmullRom(prevUv));
    const float3 rawYCoCg = RgbToYCoCg(current);
    float3 currentYCoCg = rawYCoCg;
    const float speedPixels = length(velocity * screenParams.xy);

    // 깜빡임 감지: 지난 값 ±f 는 걸러지면 부호가 섞이므로 가장 가까운 픽셀을 Load
    // (정지 픽셀만 쓰므로 어긋나도 반 픽셀 안)
    float gamma = kClipGamma;
    float flickerOut = 0.0f;
    if (postBlur.w > 0.0f)
    {
        const int2 historyPixel = clamp(int2(prevUv * screenParams.xy), int2(0, 0), int2(screenParams.xy) - 1);
        const float prev = historyTexture.Load(int3(historyPixel, 0)).a;
        float f = saturate(abs(prev));
        float side = prev >= 0.0f ? 1.0f : -1.0f;
        const float d = log2(1.0f + max(rawYCoCg.x, 0.0f)) - log2(1.0f + max(historyRaw.x, 0.0f));
        if (speedPixels > kFlickerStillSpeed)
        {
            f *= 0.5f;   // 움직이는 픽셀: 재투영 오차가 오르내림처럼 보일 수 있어 빠르게 잊음 (속도 비중이 맡음)
        }
        else if (abs(d) > kFlickerThreshold)
        {
            const float s = d >= 0.0f ? 1.0f : -1.0f;
            f = s != side ? min(f + kFlickerRise, 1.0f) : f * kFlickerDecay;   // 방향이 바뀌면 올리고, 같은 방향이면 진짜 변화로 보고 내림
            side = s;
        }
        else
        {
            f *= kFlickerDecay;
        }
        gamma = lerp(kClipGamma, postBlur.w, f);
        flickerOut = side * f;
    }
    if (filterWidth > 0.0f)
    {
        currentYCoCg = lerp(rawYCoCg, filtered / max(filterWeight, 1e-6f), max(abs(flickerOut), postBloom.y));
    }

    // (5) 클립 (깜빡이는 정지 픽셀은 상자가 넓음)
    const float3 history = ClipTowardCenter(historyRaw, mean, sigma * gamma);

    // (6) 이번 프레임 비중: 고정, 또는 팽창 속도의 픽셀 길이로 정지 → 빠른 비중
    float alpha = postBlur.x;
    if (velocityFeedback)
    {
        alpha = lerp(postBlur.x, postBlur.z, saturate(speedPixels / postBlur.y));
    }
    alpha *= 1.0f - kFlickerAlphaScale * abs(flickerOut);   // 깜빡이는 정지 픽셀은 더 오래 평균 (감지를 끄면 flickerOut = 0)

    // 밝기 역가중 섞기
    const float wCurrent = alpha / (1.0f + max(currentYCoCg.x, 0.0f));
    const float wHistory = (1.0f - alpha) / (1.0f + max(history.x, 0.0f));
    const float3 result = (currentYCoCg * wCurrent + history * wHistory) / (wCurrent + wHistory);
    return float4(max(YCoCgToRgb(result), 0.0f), flickerOut);
}
