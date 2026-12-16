// 검 궤적 (docs/features/sword-trail/sword-trail-plan.html).
// 궤적 셋 (Layout_Trail) 의 b8 상수와 t21 단면 배열, 파티클 깊이 셋의 t23,
// VS → PS 구조체, 연기 줄무늬에 쓰는 값 노이즈.
// 상수버퍼와 구조체 배치는 Graphics/ShaderConstants.h 의 TrailConstants·TrailSection 과 바이트 단위로 같아야 함.
#ifndef SHERLOCK_TRAIL_HLSLI
#define SHERLOCK_TRAIL_HLSLI

#include "Common.hlsli"

// b8: 궤적 하나 (64 바이트). CPU 가 프레임에 한 번 올림 (Renderer::UpdateTrails).
cbuffer Trail : register(b8)
{
    float3 trailColor;        // 선형 RGB × intensity
    float trailLifetime;      // 단면 수명 (초)
    float3 trailDrift;        // 표류 속도 (m/s, 월드) → VS: 나이만큼 밂
    float trailOpacity;       // 0..1
    float trailHeadGlow;      // 새 부분 밝기 더하기
    float trailStreaks;       // 칼날 방향 줄무늬 주파수
    float trailErosion;       // 침식 세기 0..1
    float trailSoftDistance;  // 소프트 페이드 거리 (m). 0 = 끔
    float trailTime;          // 궤적 시계를 감은 값 (초)
    uint trailBlendMode;      // 0 가산, 1 알파
    uint trailSectionCount;   // 단면 수
    float trailPadding;
}

// 단면 하나 (32 바이트). 이웃한 두 단면이 사각형 하나.
// age < 0 이면 새 띠의 첫 단면 (실제 나이 = −age − 1) — 앞 단면과 잇지 않음.
struct TrailSection
{
    float3 a;      // 밑동 (월드)
    float age;     // 나이 (초)
    float3 b;      // 끝 (월드)
    float birth;   // 줄무늬 좌표 (띠 안 상대 시각 + 띠 씨앗)
};

StructuredBuffer<TrailSection> trailSections : register(t21);

// t23: 이 뷰의 깊이 (파티클 깊이 셋, DepthRead). 바닥·벽과 만나는 곳을 흐리게 함.
Texture2D<float> trailSceneDepth : register(t23);

struct TrailVSOutput
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;      // x = 나이 / 수명 (0 새 → 1 사라짐), y = 칼날 위치 (0 밑동 → 1 끝)
    float birth : TEXCOORD1;    // 줄무늬 좌표 (휘두른 방향)
    float viewZ : TEXCOORD2;    // 뷰 공간 z (소프트 페이드)
};

// ---- 값 노이즈 (상태 없음 — 같은 입력이면 같은 값, 스크린샷이 결정적) ----
uint TrailHash(uint v)
{
    // PCG (Jarzynski & Olano 2020). Particle.hlsli 의 PcgHash 와 같은 식
    // (그 파일은 b8 을 다른 cbuffer 로 선언하므로 include 하지 않음).
    const uint state = v * 747796405u + 2891336453u;
    const uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float TrailHash2(int2 cell)
{
    const uint h = TrailHash(asuint(cell.x) * 73856093u ^ TrailHash(asuint(cell.y) * 19349663u));
    return (h >> 8) * (1.0f / 16777216.0f);
}

// 격자 꼭짓점의 난수를 부드럽게 (3t² − 2t³) 보간한 값 노이즈. 0..1.
float TrailValueNoise(float2 p)
{
    const float2 cellF = floor(p);
    const int2 cell = int2(cellF);
    float2 f = p - cellF;
    f = f * f * (3.0f - 2.0f * f);
    const float n00 = TrailHash2(cell);
    const float n10 = TrailHash2(cell + int2(1, 0));
    const float n01 = TrailHash2(cell + int2(0, 1));
    const float n11 = TrailHash2(cell + int2(1, 1));
    return lerp(lerp(n00, n10, f.x), lerp(n01, n11, f.x), f.y);
}

// 세 옥타브. 옥타브마다 좌표를 조금 비틀어 격자 방향이 겹쳐 보이지 않게. 0..1.
float TrailFbm(float2 p)
{
    float n = 0.5f * TrailValueNoise(p);
    n += 0.25f * TrailValueNoise(p * 2.03f + float2(17.1f, 3.7f));
    n += 0.125f * TrailValueNoise(p * 4.01f + float2(-9.3f, 31.7f));
    return n * (1.0f / 0.875f);
}

#endif // SHERLOCK_TRAIL_HLSLI
