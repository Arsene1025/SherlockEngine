#include "Lightning.hlsli"

// 낙뢰 VS. 정점 버퍼 없이 Draw((점 수 − 1) × 6) — 구간 하나 (이웃한 두 점) = 사각형 하나 = 삼각형 2개, 정점 6개.
// 경로는 월드에 고정되어 있고, 폭 방향만 카메라를 향함: 옆 = normalize(cross(접선, 카메라 − 점)).
// 접선은 점마다 이웃 두 점으로 구함 →
// 이웃한 두 사각형이 같은 모서리를 써서 꺾인 곳에 틈·겹침이 없음 (가산에서 밝은 점이 안 생김).
// 후처리 단계(TAA 뒤)에서 그리므로 지터 없는 행렬(unjitteredViewProj)로 투영 — 띠가 프레임마다 흔들리지 않음.
//
//   b0  : PerFrame (view, proj, unjitteredViewProj, cameraPosition, screenParams —
//       뷰마다 올라오므로 미리보기 뷰도 같은 드로우)
//   b8  : 번개 상수
//   t21 : 점 배열

// 모서리 6개: x = 구간 안 점 (0 = 앞 점 i, 1 = 뒤 점 i + 1), y = 0 왼쪽 / 1 오른쪽
static const uint2 kLightningCorners[6] =
{
    uint2(0, 0), uint2(0, 1), uint2(1, 1),
    uint2(0, 0), uint2(1, 1), uint2(1, 0),
};

float DecodeBrightness(float b)
{
    return b < 0.0f ? -b - 1.0f : b;
}

LightningVSOutput VS_Lightning(uint vertexId : SV_VertexID)
{
    const uint segment = vertexId / 6;
    const uint2 corner = kLightningCorners[vertexId % 6];
    const LightningPoint p0 = lightningPoints[segment];
    const LightningPoint p1 = lightningPoints[segment + 1];

    LightningVSOutput output;
    output.position = float4(0.0f, 0.0f, 0.0f, 1.0f);
    output.u = 0.0f;
    output.brightness = 0.0f;
    output.viewZ = 0.0f;
    // 뒤 점이 새 줄의 시작(두 줄 사이)이거나 선도가 아직 닿지 않은 구간:
    // 여섯 정점을 한 점으로 모아 넓이 0 (래스터라이저가 버림)
    if (p1.brightness < 0.0f || max(p0.progress, p1.progress) > lightningReveal)
    {
        return output;
    }

    const uint j = segment + corner.x;
    // FXC 는 구조체에 삼항 연산자를 쓸 수 없음
    LightningPoint p = p1;
    if (corner.x == 0)
    {
        p = p0;
    }
    // 같은 줄 안의 이웃: 앞 = 줄의 첫 점이면 자기 자신, 뒤 = 다음 점이 새 줄이거나 끝이면 자기 자신
    const uint prev = (j > 0 && p.brightness >= 0.0f) ? j - 1 : j;
    const uint next = (j + 1 < lightningPointCount && lightningPoints[j + 1].brightness >= 0.0f) ? j + 1 : j;
    const float3 tangent = lightningPoints[next].position - lightningPoints[prev].position;
    float3 side = cross(tangent, cameraPosition - p.position);
    if (dot(side, side) < 1e-10f)
    {
        side = cross(tangent, float3(0.0f, 0.0f, 1.0f));   // 카메라가 선 위에 있음 — 아무 수직 방향
    }
    side = normalize(side);

    // 폭: 가지는 0.6 배. 이 깊이에서 한 픽셀의 월드 길이로 최소 폭을 지키고, 넓힌 만큼 밝기를 나눔 (빛의 양 유지)
    float width = lightningWidth * (p.isBranch > 0.5f ? 0.6f : 1.0f);
    const float pointViewZ = mul(float4(p.position, 1.0f), view).z;
    const bool perspective = proj[2][3] > 0.5f;
    const float worldPerPixel = (perspective ? 2.0f * pointViewZ : 2.0f) / (proj[1][1] * screenParams.y);
    const float minWidth = lightningMinPixelWidth * worldPerPixel;
    float energy = 1.0f;
    if (width < minWidth)
    {
        energy = width / minWidth;
        width = minWidth;
    }

    const float sign = corner.y == 0 ? -1.0f : 1.0f;
    const float3 world = p.position + side * (0.5f * sign * width);
    output.position = mul(float4(world, 1.0f), unjitteredViewProj);
    output.u = sign;
    output.brightness = DecodeBrightness(p.brightness) * energy * (p.isBranch > 0.5f ? lightningBranchFade : 1.0f);
    output.viewZ = mul(float4(world, 1.0f), view).z;
    return output;
}
