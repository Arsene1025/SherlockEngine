#include "GBuffer.hlsli"
#include "Ssr.hlsli"

// 화면 공간 반사 ② 합성
// (docs/features/puddle-water/puddle-water-plan.html 3.2).
// 디퍼드 라이팅 (ShadeEnvironment → EnvironmentLighting) 이 hdr 에 더해 둔
// 큐브맵 반사 P · W · I · ao 를 빼고 SSR 색 S · W · ao 를 신뢰도 c 만큼 더함:
//   hdr += (S · ao − P · I · ao) · W · c · 세기
//   P   = 프리필터 큐브 (R, 거칠기 밉) × iblTint (환경이 없으면 ambientColor)
//   W   = F0 · A + F90 · B (BRDF LUT 또는 근사 — 프레넬이 여기 들어 있음)
//   I   = IBL 세기 (환경이 없으면 1)
//   ao  = 라이팅과 같은 재질 AO·SSAO 합
// S 는 이미 씬의 빛이라 I 를 곱하지 않음.
// 위 값은 모두 라이팅과 같은 G-buffer 값·같은 함수 순서로 구함.
// c = 0 이면 아무것도 바뀌지 않음. 더하는 값이 음수일 수 있음 (hdr 는 RGBA16F).
// 반사 프로브가 있으면 라이팅이 더한 반사가 P · I 가 아니라
// P · I + 델타 (ReflectionProbe.hlsli) 라 빼는 항도 같게 함
// (docs/features/puddle-water/reflection-probe-plan.html 4단계).
// 프로브가 없으면 예전 식 그대로.
// 대상이 아닌 픽셀 (셰이딩 모델 1~3, 클리어코트, 거친 면, 하늘) 은
// 추적이 a = 0 을 써 두어 이 패스에서 버림.
// 디버그 뷰 24: 추적이 쓴 진단 색을 그대로 덮어씀 (블렌드를 끈 PSO).

Texture2D<float4> ssrColorIn : register(t44);

float4 PS_SsrComposite(float4 position : SV_POSITION) : SV_TARGET
{
    const int2 pixel = int2(position.xy);
    const float4 ssr = ssrColorIn.Load(int3(pixel, 0));
    if (ssrJitter.z > 0.5f)
    {
        return float4(ssr.rgb, 1.0f);
    }
    if (ssr.a <= 0.0f)
    {
        discard;
    }

    const float depth = gbufferDepth.Load(int3(pixel, 0));
    const float3 worldPosition = ReconstructWorldPosition(position.xy, depth);
    const SurfaceData s = LoadGBufferSurface(pixel);
    const float3 V = SafeNormalize(cameraPosition - worldPosition, float3(0.0f, 0.0f, -1.0f));
    // AO: 디퍼드 라이팅과 같은 합 (기본 min, 설정이면 곱)
    const float ssao = aoParams.x > 0.5f ? ssaoTexture.Load(int3(pixel, 0)) : 1.0f;
    const float ao = aoParams.y > 0.5f ? s.ao * ssao : min(s.ao, ssao);

    // EnvironmentLighting (Shading.hlsli) 의 반사 항과 같은 순서
    const float NdotV = max(dot(s.normal, V), 0.0f);
    float3 prefiltered = ambientColor;
    float intensity = 1.0f;
    if (environmentParams.w > 0.5f)
    {
        const float maxLod = max(environmentParams.y - 1.0f, 0.0f);
        prefiltered = prefilteredMap.SampleLevel(environmentSampler, reflect(-V, s.normal), s.roughness * maxLod).rgb * iblTint.rgb;
        intensity = environmentParams.x;
    }
    const float2 brdf = outputParams.z > 0.5f
        ? brdfLut.SampleLevel(environmentSampler, float2(NdotV, 1.0f - s.roughness), 0.0f).rg
        : EnvBRDFApprox(s.roughness, NdotV);
    const float3 W = s.F0 * brdf.x + s.F90 * brdf.y;

    float3 environmentSpecular = prefiltered * intensity;
    if (ReflectionProbesActive())
    {
        environmentSpecular += ReflectionProbeDelta(worldPosition, reflect(-V, s.normal), s.roughness, prefiltered * intensity);
    }
    const float3 delta = (ssr.rgb - environmentSpecular) * W * ao * (ssr.a * ssrFade.x);
    return float4(delta, 0.0f);   // 알파는 블렌드가 기존 값을 유지 (Zero, One)
}
