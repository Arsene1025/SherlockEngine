#include "Outline.hlsli"

// 단색. 찍기 드로우는 PSO 의 쓰기 마스크가 0 이라 이 값이 버려지고 스텐실만 남음.
float4 PS_Outline() : SV_TARGET
{
    return float4(outlineColor.rgb, 1.0f);
}
