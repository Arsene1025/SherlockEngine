#include "Trail.hlsli"

// 검 궤적 VS. 정점 버퍼 없이 Draw((단면 수 − 1) × 6) — 구간 하나 (이웃한 두 단면) = 사각형 하나 = 삼각형 2개, 정점 6개.
// SV_VertexID → 구간 번호와 모서리 (어느 단면의 밑동·끝인지). 단면은 CPU 가 보간까지 끝내 올림 (Renderer::UpdateTrails).
//
//   b0  : PerFrame (view, proj — 뷰마다 다시 올라오므로 미리보기 뷰도 같은 드로우로 그려짐)
//   b8  : 궤적 상수
//   t21 : 단면 배열
//
// 월드 공간 면이라 카메라를 향해 돌리지 않음 (컬링 없는 PSO 로 뒷면도 보임).

// 모서리 6개: x = 구간 안 단면 (0 = 앞 단면 i, 1 = 뒤 단면 i + 1), y = 0 밑동 / 1 끝
static const uint2 kTrailCorners[6] =
{
    uint2(0, 0), uint2(0, 1), uint2(1, 1),
    uint2(0, 0), uint2(1, 1), uint2(1, 0),
};

TrailVSOutput VS_Trail(uint vertexId : SV_VertexID)
{
    const uint segment = vertexId / 6;
    const uint2 corner = kTrailCorners[vertexId % 6];
    const TrailSection next = trailSections[segment + 1];

    TrailVSOutput output;
    // 뒤 단면이 새 띠의 시작이면 두 띠 사이 — 여섯 정점을 한 점으로 모아 넓이 0 (래스터라이저가 버림)
    if (next.age < 0.0f)
    {
        output.position = float4(0.0f, 0.0f, 0.0f, 1.0f);
        output.uv = float2(1.0f, 0.0f);
        output.birth = 0.0f;
        output.viewZ = 0.0f;
        return output;
    }

    // FXC 는 구조체에 삼항 연산자를 쓸 수 없음
    TrailSection s = next;
    if (corner.x == 0)
    {
        s = trailSections[segment];
    }
    const float age = s.age < 0.0f ? -s.age - 1.0f : s.age;
    // 오래된 면일수록 표류 방향으로 밀림 (연기가 피어오름)
    const float3 world = (corner.y == 0 ? s.a : s.b) + trailDrift * age;
    const float4 viewPosition = mul(float4(world, 1.0f), view);
    output.position = mul(viewPosition, proj);
    output.uv = float2(age / trailLifetime, (float)corner.y);
    output.birth = s.birth;
    output.viewZ = viewPosition.z;
    return output;
}
