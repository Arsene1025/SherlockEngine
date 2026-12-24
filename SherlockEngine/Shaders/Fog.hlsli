// 안개 평가 (Scene/FogSettings.h). 안개 패스 (FogPixelShader.hlsl) 와 반투명 재질 (BasicPixelShader.hlsl) 이 같은 함수를 씀.
//
// 결과는 두 값: 카메라까지 오며 더해지는 빛 (inScattering) 과 뒤의 빛이 남는 비율 (transmittance).
//   화면 색 = 원래 색 × transmittance + inScattering
// 볼륨 포그도 같은 두 값을 내므로, 더할 때는 EvaluateFog 안만 바꾸면 됨 (pixel 과 거리로 3D 격자를 읽음).
//
// 지금은 높이 안개 하나. 카메라 → 그 점 선분 위의 밀도를 적분함:
//   밀도(y) = density × exp(−k × (y − base)),   선분 위 y = camY + dirY × s
//   τ = density × exp(−k × (camY − base)) × L × (1 − exp(−k × dirY × L)) / (k × dirY × L)      (L = 선분 길이 − 시작 거리)
// b0: fogColor (rgb 색, a 밀도), fogParams (x 높이 감쇠 k, y 기준 높이, z 시작 거리, w 상한),
//     fogSky (x 하늘 거리, y 반투명이 스스로 안개를 받음)
#ifndef FOG_HLSLI
#define FOG_HLSLI

struct FogResult
{
    float3 inScattering;
    float transmittance;
};

// 높이 안개가 덮는 정도 0..1. rayLength = ray 의 길이, pathLength = 안개를 지나는 거리 (하늘은 skyDistance)
float HeightFogCover(float3 ray, float rayLength, float pathLength)
{
    const float3 dir = ray / rayLength;
    const float distance = max(pathLength - fogParams.z, 0.0f);
    const float k = fogParams.x;
    const float atCamera = fogColor.a * exp(clamp(-k * (cameraPosition.y - fogParams.y), -20.0f, 20.0f));
    const float t = k * dir.y * distance;
    const float along = abs(t) > 1e-3f ? (1.0f - exp(clamp(-t, -40.0f, 40.0f))) / t : 1.0f - 0.5f * t;
    const float tau = max(atCamera * distance * along, 0.0f);
    return min(1.0f - exp(-tau), fogParams.w);
}

// world = 표면의 월드 위치. sky 면 방향만 쓰고 거리는 skyDistance 로 봄.
// pixel = SV_Position.xy. 높이 안개는 쓰지 않음 (화면 격자를 읽는 볼륨 포그용 자리).
FogResult EvaluateFog(float3 world, bool sky, float2 pixel)
{
    const float3 ray = world - cameraPosition;
    const float rayLength = max(length(ray), 1e-4f);
    const float cover = HeightFogCover(ray, rayLength, sky ? fogSky.x : rayLength);
    FogResult fog;
    fog.inScattering = fogColor.rgb * cover;
    fog.transmittance = 1.0f - cover;
    return fog;
}

// 알파를 미리 곱한 색에 안개를 씌움. 불투명이면 alpha = 1
float3 ApplyFog(float3 premultiplied, float alpha, FogResult fog)
{
    return premultiplied * fog.transmittance + fog.inScattering * alpha;
}

#endif
