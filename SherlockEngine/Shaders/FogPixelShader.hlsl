#include "GBuffer.hlsli"
#include "Fog.hlsli"

// 안개 패스 (Scene/FogSettings.h, Renderer::RenderFog). 풀스크린 삼각형.
// rgb = 더해지는 빛, a = 1 − 투과율. 블렌드 One / InvSrcAlpha 라 hdr × 투과율 + 더해지는 빛이 됨.
// 깊이 (t23) 로 월드 위치를 되살려 카메라와 그 점 사이의 안개를 구함.
// 반투명은 깊이를 쓰지 않아 여기서는 배경 거리로 덮이게 되므로, 이 패스 뒤에 그려 자기 거리만큼 안개를 받음.
float4 PS_Fog(float4 position : SV_POSITION) : SV_TARGET
{
    const float depth = gbufferDepth.Load(int3(int2(position.xy), 0));
    const bool sky = depth >= 1.0f;
    const FogResult fog = EvaluateFog(ReconstructWorldPosition(position.xy, sky ? 0.5f : depth), sky, position.xy);
    return float4(fog.inScattering, 1.0f - fog.transmittance);
}
