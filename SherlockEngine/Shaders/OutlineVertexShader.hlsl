#include "Outline.hlsli"

// 정적 메시. 입력 레이아웃은 메인과 같은 VERTEX — VS 는 POSITION·NORMAL 만 읽음 (ShadowVS 와 같은 규칙).
float4 VS_Outline(OutlineVSInput input) : SV_POSITION
{
    const float4 worldPosition = mul(float4(input.position, 1.0f), world);
    const float3 worldNormal = normalize(mul(float4(input.normal, 0.0f), worldInvTranspose).xyz);
    return ExtrudeOutline(mul(worldPosition, unjitteredViewProj), worldNormal);
}
