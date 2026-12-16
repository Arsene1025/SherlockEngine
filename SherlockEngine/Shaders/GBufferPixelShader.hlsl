// G-buffer 패스 PS (2단계 디퍼드).
// 재질을 포워드와 같은 함수로 읽어(MaterialSurface.hlsli) MRT 7장에 나눠 씀.
// 조명은 계산하지 않음 — 디퍼드 라이팅 패스가 화면 픽셀마다 한 번만 함
// (오버드로가 조명 비용을 늘리지 않음).
// 배치와 인코딩은 GBuffer.hlsli 머리 주석 참고.
// 이 패스로 오는 재질: 불투명·컷아웃 중 unlit 이 아니고, 투과가 없고,
// 코팅 노멀 맵이 없는 것 (C++ Renderer::CanUseDeferred).
#include "MaterialSurface.hlsli"
#include "GBuffer.hlsli"
#include "Velocity.hlsli"
#include "Hair.hlsli"   // 머리카락 디퍼드 (stage5-plan 3.7): 디더 문턱값·가닥 방향. 다른 재질은 쓰지 않음 (재질 상수 분기)

struct GBufferOutput
{
    float4 emission : SV_Target0;   // view.hdr: 라이팅 패스가 이 위에 환경광 + 직접광을 가산함
    float4 gb0 : SV_Target1;
    float4 gb1 : SV_Target2;
    float4 gb2 : SV_Target3;
    float4 gb3 : SV_Target4;
    float2 velocity : SV_Target5;   // view.velocity R16G16_FLOAT (Velocity.hlsli)
    float4 gb4 : SV_Target6;        // 셰이딩 모델·SSS 세기 (캐릭터 재질)
};

GBufferOutput PS_GBuffer(VSOutput input, bool isFrontFace : SV_IsFrontFace)
{
    input.uv = MaterialParallaxUV(input, isFrontFace);   // 패럴랙스: 이 재질의 모든 텍스처 표본이 민 UV 를 씀 (끄면 그대로)
    const float4 surface = MaterialBaseColor(input);
    // 알파 컷아웃 (glTF MASK). 구멍 난 픽셀은 깊이도 G-buffer 도 쓰지 않음.
    if (alphaCutoff > 0.0f)
    {
        // 머리카락: TAA 가 켜진 뷰는 디더 문턱값 (포워드 머리카락 PS 와 같음, Hair.hlsli)
        clip(surface.a - (shadingModel == SHADING_MODEL_HAIR ? HairAlphaThreshold(input.position.xy) : alphaCutoff));
    }
#ifdef LOD_FADE
    LodFadeClip(input.position, input.lodFade);   // 메시 LOD 크로스페이드 (GBufferLodFadePixelShader)
#endif
    // 디졸브 (Dissolve.hlsli). 버린 픽셀은 깊이도 G-buffer 도 쓰지 않음 — 뒤의 물체가 그대로 보임.
    DissolveClip(DissolveNoise(input.uv));
    const SurfaceData s = EvaluateMaterialSurface(input, isFrontFace, surface);

    GBufferOutput o;
    // 디버그 뷰가 켜져 있으면 발광을 쓰지 않음 —
    // 라이팅 패스가 디버그 색을 가산하므로 그 아래가 0 이어야 포워드와 같은 색.
    const bool debugView = debugParams.x > 0.5f;
    o.emission = float4(debugView ? float3(0.0f, 0.0f, 0.0f) : s.emission, surface.a);
    o.gb0 = float4(s.albedo, s.ao);
    o.gb1 = float4(EncodeOct(s.normal), EncodeOct(s.geometricNormal));
    o.gb2 = float4(s.F0, s.roughness);
    o.gb3 = float4(s.metallic, s.F90, s.clearcoat, s.clearcoatRoughness);
    o.velocity = VelocityUV(input.currClip, input.prevClip);
    o.gb4 = MaterialCharacterData(input.uv);
    // 머리카락 (stage5-plan 3.7): F90·클리어코트를 쓰지 않으므로 GB3 의 g·b·a 를 다르게 씀 —
    //   g = 1차 기울임 + 0.5, b = 투과 세기 ÷ 4, a = 2차 기울임 + 0.5 (r 금속성은 그대로).
    // GB4: r = 2 (Kajiya-Kay) / 3 (Marschner),
    //   g = 다중 산란 배율 × 127/255 (1 이 정확히 담기게, 최대 약 2), b·a = 가닥 각도 16 비트.
    // 각도의 기저는 라이팅 패스가 읽을 노멀 (GB1 의 FP16 옥타헤드럴을 되살린 값) 로 만듦 —
    // 양쪽 기저가 같아야 각도가 같은 방향을 가리킴.
    [branch]
    if (shadingModel == SHADING_MODEL_HAIR)
    {
        const HairData hair = EvaluateHair(input, s);
        const float3 storedNormal = DecodeOct(f16tof32(f32tof16(EncodeOct(s.normal))));
        o.gb3 = float4(s.metallic, saturate(hair.shift.x + 0.5f), saturate(hair.transmission * 0.25f), saturate(hair.shift.y + 0.5f));
        o.gb4 = float4((hair.model > 0.5f ? 3.0f : 2.0f) / 255.0f, saturate(hair.scatter * (127.0f / 255.0f)), EncodeHairStrand(hair.tangent, storedNormal));
    }
    return o;
}
