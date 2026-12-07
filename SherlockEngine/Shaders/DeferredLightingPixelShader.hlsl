// 디퍼드 라이팅 패스 PS (2단계). 화면을 덮는 삼각형(ScreenVS) 하나로, 픽셀마다 G-buffer 를 읽어 포워드와 같은
// 조명 함수(Shading.hlsli)를 한 번 부름. 출력은 view.hdr 에 가산 블렌딩 (One + One) — G-buffer 패스가 써 둔 발광 위에
// 환경광 + 직접광이 더해짐. 깊이 1 (아무것도 안 그려진 배경)은 버림 — 하늘은 뒤의 포워드 패스가 그림.
//
// 입력: G-buffer 셋 (GBuffer.hlsli: t23 깊이, t25~t28, t29 SSAO, t32 GB4) + 프레임 셋 (조명·그림자·IBL·클러스터).
//
// SSS 변형 (DeferredLightingSssPixelShader.hlsl 이 SHERLOCK_SSS_SPLIT 을 정의하고 이 파일을 include, docs/plan/character-materials-plan.html
// 4.6): 출력이 둘. SV_Target0 → view.hdr 가산 (피부 픽셀은 반사만, 아닌 픽셀은 원래와 같은 합), SV_Target1 → view.sssDiffuse 덮어쓰기
// (피부 픽셀은 알베도를 곱하기 전 확산 조도, 아닌 픽셀은 0). 모든 반환 경로가 두 출력을 다 씀. 이 변형은 디버그 뷰 0 (조명) 과
// 20 (블러 전 SSS 조도) 에서만 씀 — 다른 디버그 뷰는 원래 PSO.
#include "GBuffer.hlsli"

#ifdef SHERLOCK_SSS_SPLIT
struct LightingOutput
{
    float4 color : SV_Target0;
    float4 sssDiffuse : SV_Target1;
};
#define LIGHTING_OUTPUT LightingOutput
#define LIGHTING_SEMANTIC
#else
#define LIGHTING_OUTPUT float4
#define LIGHTING_SEMANTIC : SV_TARGET
#endif

LIGHTING_OUTPUT PS_DeferredLighting(float4 position : SV_POSITION) LIGHTING_SEMANTIC
{
    const int2 pixel = int2(position.xy);
    const float depth = gbufferDepth.Load(int3(pixel, 0));
    if (depth >= 1.0f)
    {
        discard;
    }

    // 위치는 저장하지 않고 깊이에서 복원함 (GBuffer.hlsli).
    const float3 worldPosition = ReconstructWorldPosition(position.xy, depth);
    const SurfaceData s = LoadGBufferSurface(pixel);
    const float3 viewDirection = SafeNormalize(cameraPosition - worldPosition, float3(0.0f, 0.0f, -1.0f));
    const float viewZ = ViewDepthFromDevice(depth);

    // SSAO (5단계). 꺼져 있으면 1. 재질 AO 와 합치는 방식: 기본 min (같은 가림을 두 번 세지 않음), 또는 곱.
    const float ssao = aoParams.x > 0.5f ? ssaoTexture.Load(int3(pixel, 0)) : 1.0f;
    const float ao = aoParams.y > 0.5f ? s.ao * ssao : min(s.ao, ssao);

#ifdef SHERLOCK_SSS_SPLIT
    // 피부 픽셀 (GB4 의 셰이딩 모델 1): 반사는 hdr 로, 확산 조도는 sssDiffuse 로. SSS 세기 0 인 피부도 나눔 — 블러 폭이 0 이라
    // 블러 뒤 알베도를 곱해 그대로 돌아옴.
    LightingOutput o;
    const bool skin = (uint)round(LoadGBufferCharacter(pixel).r * 255.0f) == 1u;
    if (skin)
    {
        float3 irradiance;
        const float3 environment = ShadeEnvironmentSplit(s, viewDirection, ao, irradiance);
        const float3 color = ShadeLightsSplit(s, worldPosition, viewDirection, position.xy, viewZ, environment, irradiance);
        // 디버그 뷰 20: 블러 전 조도를 화면에 (반사는 빼고). 블러 패스는 이 뷰에서 돌지 않음.
        const bool debugSss = (int)debugParams.x == 20;
        o.color = float4(debugSss ? irradiance : color, 0.0f);
        o.sssDiffuse = float4(irradiance, 0.0f);
    }
    else
    {
        const float3 environment = ShadeEnvironment(s, viewDirection, ao);
        const float3 color = ShadeLights(s, worldPosition, viewDirection, position.xy, viewZ, environment);
        o.color = float4((int)debugParams.x == 20 ? float3(0.0f, 0.0f, 0.0f) : color, 0.0f);
        o.sssDiffuse = float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    return o;
#else
    // 디버그 뷰. 알파 0 으로 내보냄 — 블렌드가 알파는 기존 값을 유지함 (Zero, One).
    const int debugView = (int)debugParams.x;
    float3 debugColor;
    if (SurfaceDebugColor(debugView, s, worldPosition, debugColor)) return float4(debugColor, 0.0f);
    if (ClusterDebugColor(debugView, position.xy, viewZ, debugColor)) return float4(debugColor, 0.0f);
    if (debugView == 13) return float4(ssao, ssao, ssao, 0.0f);
    if (debugView == 19) return float4(CharacterDebugColor(LoadGBufferCharacter(pixel)), 0.0f);
    if (debugView == 20) return float4(0.0f, 0.0f, 0.0f, 0.0f);   // SSS 조도 (SSS 변형이 그림). 이 PSO 면 피부가 없는 프레임 — 검정

    // 환경광은 AO 를 받고 (가려진 곳에 하늘빛이 덜 듦), 직접광은 받지 않음 (그림자가 그 역할을 함).
    const float3 environment = ShadeEnvironment(s, viewDirection, ao);
    const float3 color = ShadeLights(s, worldPosition, viewDirection, position.xy, viewZ, environment);
    return float4(color, 0.0f);
#endif
}
