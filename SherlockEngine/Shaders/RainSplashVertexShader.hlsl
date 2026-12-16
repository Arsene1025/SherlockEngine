#define RAIN_DRAW
#include "Rain.hlsli"

// 튐 (docs/features/rain/rain-plan.html 3단계).
// 빗방울이 면에 닿은 자리에서 작은 물방울 몇 개가 포물선을 그리며 튀었다가 다시 떨어짐.
// 빗줄기처럼 상태 없이 Draw(튐 쿼드 수 × 6) 하나. 정점 버퍼 없음.
//   - 닿은 자리·순간은 물결과 같은 RainImpactInCell (Rain.hlsli) — 물결 링이 퍼지기 시작하는 자리에서 물방울이 튐.
//     이번 주기에 빗방울이 떨어지지 않은 칸은 그리지 않음 (rainSurface.z 비율만 떨어짐).
//     칸은 카메라 주변 격자 두 겹, 카메라가 움직여도 월드에 고정.
//   - y : 그 xz 의 차폐 맵 높이 = 비가 처음 닿는 면 (지붕 위·열린 바닥). 맵 밖이거나 아무것도 없으면 그리지 않음.
//   - 물방울 위치 = 닿은 자리 + v0 t − ½ g t² (t = 닿은 뒤 지난 시간).
//     v0 은 칸·주기·물방울 번호의 해시 — 수평 방향은 황금각으로 흩고,
//     위(0.8~1.6 m/s)와 옆(0.3~1.0 m/s) 속도 모두에 rainSplashSpeed 를 곱함.
//     다시 닿는 순간 (t = 2 v0.y / g) 에 사라짐.
//   - 거리에 따른 물방울 수: 쿼드 번호 앞쪽은 모든 칸 × rainSplashFarDrops 개,
//     뒤쪽은 카메라 둘레 rainSplashNearRadius 를 덮는 작은 격자의 칸 × (rainSplashNearDrops − rainSplashFarDrops) 개.
//     더 내는 물방울은 번호마다 보이는 거리가 반지름의 100 % 에서 40 % 쪽으로 고르게 짧아져 (넷이면 100·85·70·55 %)
//     카메라에서 멀어질수록 하나씩 줄어들고, 경계는 밝기로 흐림. 같은 칸이면 두 구간이 같은 RainImpact 를 봄.
//
// 물방울 = 속도 방향으로 조금 늘인, 화면을 향한 쿼드. 폭은 최소 1 픽셀로 키운 만큼 어둡게 함 (빗줄기와 같음).
// 모양은 PS 가 그림.
// 플립북 (rainSplashMode = 1 은 플립북만, 2 는 물방울과 둘 다):
// 쿼드 번호의 물방울 구간 뒤에 칸마다 쿼드 하나 = 튐 하나.
// 닿은 자리에 월드 위 축으로 선 빌보드를 카메라 쪽으로 돌려 세우고,
// 닿은 뒤 지난 시간으로 아틀라스 프레임을 고름 (두 프레임을 PS 가 섞음).
// 둘 다 그릴 때는 같은 칸·같은 순간에 플립북(왕관)과 물방울이 함께 튐.

static const float kSplashGravity = 9.8f;     // m/s²
static const float kSplashStretch = 0.012f;   // 물방울을 속도 × 이 시간 (초) 만큼 늘임 (움직임 방향이 보이게)

// x = 가로 −1..1, y = 길이 방향 −1 (꼬리) .. 1 (머리)
static const float2 kDropCorners[6] =
{
    float2(-1.0f, -1.0f), float2(-1.0f, 1.0f), float2(1.0f, 1.0f),
    float2(-1.0f, -1.0f), float2(1.0f, 1.0f), float2(1.0f, -1.0f),
};

// 플립북 아틀라스 배치. Projects/SherlockTestScenes/Scripts/Tests/make_rain_splash_flipbook.py 와 같아야 함:
// 8 × 8 칸, 변형 4 개 × 16 프레임 (변형 v 의 프레임 f = 칸 v × 16 + f, 왼쪽 위부터 가로로).
// 칸 안 그림은 15° 위에서 본 옆모습, 칸 가로 가운데가 닿은 자리,
// 칸 아래에서 kFlipAnchor 높이가 그림의 맨 아래 (앞쪽 바닥 고리) — 이 줄을 면 높이에 둠.
static const uint kFlipColumns = 8;
static const uint kFlipRows = 8;
static const uint kFlipFrames = 16;
static const uint kFlipVariants = 4;
static const float kFlipAnchor = 0.04f;
static const float kFlipbookDuration = 0.25f;   // 튐 한 번의 길이 (초, 속도 배율 1). RendererRain.cpp 의 kFlipbookDuration 과 같아야 함

RainVSOutput CulledSplash()
{
    RainVSOutput output;
    output.position = float4(0.0f, 0.0f, -1.0f, 1.0f);
    output.quad = float2(0.0f, 0.0f);
    output.color = float3(0.0f, 0.0f, 0.0f);
    output.extra = float2(0.0f, 0.0f);
    output.quad2 = float2(0.0f, 0.0f);
    return output;
}

float2 FlipbookUv(uint frame, float2 local)
{
    const float2 cell = float2(frame % kFlipColumns, frame / kFlipColumns);
    return (cell + local) / float2(kFlipColumns, kFlipRows);
}

// 플립북 튐 하나 (corner: x 가로 −1..1, y 아래 −1 .. 위 1).
RainVSOutput FlipbookSplash(uint hc, float2 xz, float surface, float age, float distanceFade, float2 corner)
{
    const float size = rainSplashFlipbookSize;
    // 카메라 쪽을 보는 세로 빌보드: 오른쪽 = 카메라→튐 방향 (xz) 의 오른쪽. 바로 위에서 보면 아무 방향
    float2 forward = xz - cameraPosition.xz;
    forward = dot(forward, forward) > 1.0e-8f ? normalize(forward) : float2(0.0f, 1.0f);
    const float3 right = float3(forward.y, 0.0f, -forward.x);
    const float up = (corner.y * 0.5f + 0.5f - kFlipAnchor) * size;
    const float3 world = float3(xz.x, surface, xz.y) + right * (corner.x * 0.5f * size) + float3(0.0f, up, 0.0f);
    const float4 viewPosition = mul(float4(world, 1.0f), view);
    if (viewPosition.z <= 0.02f) return CulledSplash();

    // 프레임: 16 프레임이 duration 동안 지나감
    // (둘 다 방식이면 rainSplashPeriod 는 물방울 비행 시간이 정하므로 따로 구함).
    // 프레임 f 의 그림은 [f, f+1) / 16 구간의 평균이라 가운데 시각에 맞춰 섞음
    const float duration = min(kFlipbookDuration / rainSplashSpeed, 1.0f / kRainImpactRate - 0.01f);
    if (age >= duration) return CulledSplash();
    const float position = saturate(age / duration) * kFlipFrames - 0.5f;
    const float first = clamp(floor(position), 0.0f, kFlipFrames - 1.0f);
    const float blend = saturate(position - first);
    const uint variant = RainHash(hc ^ 0x27d4eb2du) % kFlipVariants;
    const uint frame0 = variant * kFlipFrames + (uint)first;
    const uint frame1 = variant * kFlipFrames + min((uint)first + 1u, kFlipFrames - 1u);
    // 반은 좌우를 뒤집어 같은 그림이 덜 보이게
    const float mirror = (RainHash(hc ^ 0x165667b1u) & 1u) ? -1.0f : 1.0f;
    const float2 local = float2(corner.x * mirror * 0.5f + 0.5f, 0.5f - corner.y * 0.5f);

    // 화면에서 몇 픽셀 안 되면 흐리게 (아틀라스 낮은 밉은 이웃 칸이 섞이므로 PS 가 밉을 3 까지만 씀)
    const float pixels = size / RainPixelWorldSize(viewPosition.z);
    const float sizeFade = saturate((pixels - 3.0f) / 3.0f);
    const float nearFade = smoothstep(0.0f, rainNearFade, viewPosition.z - 0.05f);

    RainVSOutput output;
    output.position = mul(viewPosition, proj);
    output.quad = FlipbookUv(frame0, local);
    output.quad2 = FlipbookUv(frame1, local);
    output.color = rainColor * (rainSplashBrightness * distanceFade * sizeFade * nearFade * RainEnvironmentScale());
    output.extra = float2(viewPosition.z, blend);
    return output;
}

RainVSOutput VS_RainSplash(uint vertexId : SV_VertexID)
{
    const uint quad = vertexId / 6;
    const float2 corner = kDropCorners[vertexId % 6];

    // 쿼드 번호 → (격자, 칸, 물방울 번호).
    // 물방울 구간: 앞쪽은 모든 칸의 물방울 0..far−1, 뒤쪽은 가까운 격자 칸의 물방울 far..near−1.
    // 그 뒤 플립북 구간: 모든 칸에 하나씩 (플립북만이면 물방울 구간이 0 개)
    const uint farDrops = max(rainSplashFarDrops, 1u);
    const uint baseQuads = 2u * rainSplashGrid * rainSplashGrid * farDrops;
    const uint nearExtra = rainSplashNearDrops > farDrops ? rainSplashNearDrops - farDrops : 0u;
    const uint dropletQuads = rainSplashMode == 1u ? 0u : baseQuads + 2u * rainSplashNearGrid * rainSplashNearGrid * nearExtra;
    const bool flipbook = quad >= dropletQuads;
    uint grid;
    uint cellIndex;
    uint drop;
    if (flipbook)
    {
        grid = rainSplashGrid;
        cellIndex = quad - dropletQuads;
        drop = 0u;
    }
    else if (quad < baseQuads)
    {
        grid = rainSplashGrid;
        cellIndex = quad / farDrops;
        drop = quad - cellIndex * farDrops;
    }
    else
    {
        const uint extra = max(rainSplashNearDrops - farDrops, 1u);
        const uint q = quad - baseQuads;
        grid = rainSplashNearGrid;
        cellIndex = q / extra;
        drop = farDrops + (q - cellIndex * extra);
    }

    // 칸 번호 → 겹·칸
    const uint perLayer = grid * grid;
    const int layer = cellIndex >= perLayer ? 1 : 0;
    const uint index = cellIndex - (uint)layer * perLayer;
    const float2 layerOffset = RainImpactLayerOffset(layer);
    const int2 cameraCell = (int2)floor(cameraPosition.xz / kRainImpactCell + layerOffset);
    const int2 cell = cameraCell - (int)(grid / 2) + int2(index % grid, index / grid);

    const RainImpact impact = RainImpactInCell(cell, layer);
    if (!impact.active) return CulledSplash();
    const float age = impact.phase / kRainImpactRate;   // 떨어진 뒤 지난 시간 (초)
    if (age >= rainSplashPeriod) return CulledSplash();
    const uint hc = impact.hash;
    const float2 xz = impact.xz;

    // 거리: 카메라에서 rainSplashRadius 쪽으로 갈수록 흐려짐. 더 내는 물방울은 번호마다 더 가까운 반지름에서 끊김
    const float distance = length(xz - cameraPosition.xz);
    float distanceFade = saturate((1.0f - distance / rainSplashRadius) / 0.25f);
    if (!flipbook && drop >= farDrops)
    {
        const float k = (float)(drop - farDrops) / (float)max(rainSplashNearDrops - farDrops, 1u);
        const float reach = rainSplashNearRadius * (1.0f - 0.6f * k);
        distanceFade *= saturate((reach - distance) / (0.15f * rainSplashNearRadius));
    }
    if (distanceFade <= 0.0f) return CulledSplash();

    if (flipbook)
    {
        // 플립북: 물방울의 비행 시간 대신 정해진 시간 동안 그림 한 장
        const float flipSurface = RainOccluderHeight(xz);
        if (flipSurface < -1.0e29f || abs(flipSurface - cameraPosition.y) > rainBoxSize.y) return CulledSplash();
        return FlipbookSplash(hc, xz, flipSurface, age, distanceFade, corner);
    }

    // 튐마다 물방울 수를 rainSplashDropsMin..rainSplashNearDrops 에서 고름
    // (번호가 그보다 뒤인 물방울은 버림). 같으면 모두 그림
    const uint dropsMin = min(max(rainSplashDropsMin, 1u), max(rainSplashNearDrops, 1u));
    const uint dropsThis = dropsMin + RainHash(hc ^ 0x7feb352du) % (max(rainSplashNearDrops, dropsMin) - dropsMin + 1u);
    if (drop >= dropsThis) return CulledSplash();

    // 물방울의 초기 속도와 비행 시간.
    // 수평 방향: 튐마다 시작 각 + 물방울마다 황금각 간격 (고르게 퍼짐) 에 ±0.4 rad 흔들림.
    // rainSplashScatter 만큼 물방울마다 완전히 무작위인 각으로 옮김 (1 이면 한쪽으로 몰린 튐도 생김)
    const uint hd = RainHash(hc ^ ((drop + 1u) * 0x9e3779b9u));
    float angle = 6.2831853f * RainHash01(hc ^ 0x85ebca6bu) + 2.3999632f * (float)drop + 0.8f * (RainHash01(hd) - 0.5f);
    if (rainSplashScatter > 0.0f)
    {
        angle = lerp(angle, 6.2831853f * RainHash01(hd ^ 0x9e3779b1u), rainSplashScatter);
    }
    const float up = lerp(0.8f, 1.6f, RainHash01(hd ^ 0x68bc21ebu)) * rainSplashSpeed;
    const float side = lerp(0.3f, 1.0f, RainHash01(hd ^ 0x02e5be93u)) * rainSplashSpeed;
    const float flight = 2.0f * up / kSplashGravity;   // 다시 면 높이로 내려오는 시간 (CPU 가 rainSplashPeriod 를 이보다 길게 잡음)
    if (age >= flight) return CulledSplash();

    const float surface = RainOccluderHeight(xz);
    if (surface < -1.0e29f) return CulledSplash();                              // 맵 밖 또는 아무것도 없음
    if (abs(surface - cameraPosition.y) > rainBoxSize.y) return CulledSplash();   // 빗줄기 상자보다 멀리 위·아래

    float2 direction;
    sincos(angle, direction.y, direction.x);
    const float3 velocity = float3(direction.x * side, up - kSplashGravity * age, direction.y * side);
    const float3 center = float3(xz.x + direction.x * side * age, surface + 0.01f + (up - 0.5f * kSplashGravity * age) * age, xz.y + direction.y * side * age);
    const float3 head = center + velocity * (0.5f * kSplashStretch);
    const float3 tail = center - velocity * (0.5f * kSplashStretch);
    const float4 headView = mul(float4(head, 1.0f), view);
    const float4 tailView = mul(float4(tail, 1.0f), view);
    const float viewZ = min(headView.z, tailView.z);
    if (viewZ <= 0.02f) return CulledSplash();

    // 화면에서 꼬리 → 머리 방향과 그 수직 (뷰 공간 xy). 거의 정면으로 날아오면 아무 방향
    float2 axis = headView.xy / max(headView.z, 0.01f) - tailView.xy / max(tailView.z, 0.01f);
    axis = dot(axis, axis) > 1.0e-12f ? normalize(axis) : float2(0.0f, 1.0f);
    const float2 across = float2(-axis.y, axis.x);

    const float size = rainSplashSize * lerp(0.6f, 1.2f, RainHash01(hd ^ 0xc2b2ae35u));
    const float width = max(size, RainPixelWorldSize(viewZ));
    const float widthScale = size / width;   // 1 픽셀로 키운 만큼 어둡게
    const float nearFade = smoothstep(0.0f, rainNearFade, viewZ - 0.05f);
    const float lifeFade = 1.0f - smoothstep(0.8f, 1.0f, age / flight);   // 다시 닿기 직전에 사라짐

    // 꼬리·머리 사이를 잇고 양 끝을 반폭만큼 늘림 (PS 의 타원이 둥근 끝이 됨)
    float4 viewPosition = lerp(tailView, headView, corner.y * 0.5f + 0.5f);
    viewPosition.xy += (across * corner.x + axis * corner.y) * (0.5f * width);

    RainVSOutput output;
    output.position = mul(viewPosition, proj);
    output.quad = corner;
    output.color = rainColor * (rainSplashBrightness * distanceFade * widthScale * nearFade * lifeFade * RainEnvironmentScale());
    output.extra = float2(viewPosition.z, -1.0f);   // y < 0 = 물방울 쿼드 (PS 가 플립북과 가름)
    output.quad2 = float2(0.0f, 0.0f);
    return output;
}
