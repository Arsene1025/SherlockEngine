// 디퍼드 데칼 상자 VS (docs/features/decal/decal-plan.html 3.7).
// 정점 버퍼 없이 SV_VertexID 0~35 로 상자의 삼각형 12 개를 만듦.
// PS 는 위치를 깊이에서 되살리므로 클립 위치만 넘김.
#include "Decal.hlsli"

float4 VS_Decal(uint vertexId : SV_VertexID) : SV_POSITION
{
    return mul(float4(DecalBoxCorner(vertexId), 1.0f), viewProj);
}
