#include "Outline.hlsli"

// 스키닝 메시. 메인 스킨 VS 와 같은 팔레트(b7)로 위치·법선을 스킨한 뒤 부풀림.
struct OutlineSkinVSInput
{
    float3 position : POSITION;
    float3 normal : NORMAL0;
    uint4 jointIndices : BLENDINDICES;
    float4 jointWeights : BLENDWEIGHT;
};

float4 VS_OutlineSkin(OutlineSkinVSInput input) : SV_POSITION
{
    const matrix skin = SkinMatrix(input.jointIndices, input.jointWeights);
    const float4 worldPosition = mul(mul(float4(input.position, 1.0f), skin), world);
    const float3 skinnedNormal = mul(float4(input.normal, 0.0f), skin).xyz;
    const float3 worldNormal = normalize(mul(float4(skinnedNormal, 0.0f), worldInvTranspose).xyz);
    return ExtrudeOutline(mul(worldPosition, unjitteredViewProj), worldNormal);
}
