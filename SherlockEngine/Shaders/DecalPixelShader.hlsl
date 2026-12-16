// 디퍼드 데칼 PS (docs/features/decal/decal-plan.html). 데칼 패스의 타깃은 G-buffer 의 일부이고 LoadOp::Load 로 이어 씀.
//
// PS_DecalColor (2단계, 색 드로우): 타깃 GB0·GB2·GB3, 하드웨어 블렌딩 SrcAlpha / InvSrcAlpha. 타깃별 쓰기 마스크
// (BuildPassDescs 의 Pass_Decal) 로 바꾸는 칸만 씀:
//   SV_Target0 GB0  rgb = 알베도          (마스크 RGB — a 의 재질 AO 는 바탕 값)
//   SV_Target1 GB2  rgb = F0              (마스크 RGB — a 의 거칠기는 3단계)
//   SV_Target2 GB3  r   = 금속성          (마스크 R — F90·코팅은 바탕 값)
// 알파는 모든 출력이 같은 불투명도 (블렌딩 계수).
// F0 는 데칼 값으로 다시 만듦 — 알베도만 바꾸면 금속 위에서 데칼이 보이지 않음 (계획 3.3).
#include "Decal.hlsli"

struct DecalColorOutput
{
    float4 albedo : SV_Target0;
    float4 f0 : SV_Target1;
    float4 metallic : SV_Target2;
};

DecalColorOutput PS_DecalColor(float4 position : SV_POSITION)
{
    const DecalPixel d = LoadDecalPixel(position);
    if (!d.valid || d.weight <= 0.0f)
    {
        discard;
    }
    const DecalSurfaceValues v = EvaluateDecalSurface(d);
    if (v.alpha <= 0.0f)
    {
        discard;
    }
    // 유전체 F0 는 0.04 고정 (재질의 ior·specular 를 쓰지 않음)
    const float3 f0 = lerp(float3(0.04f, 0.04f, 0.04f), v.albedo, v.metallic);
    DecalColorOutput o;
    o.albedo = float4(v.albedo, v.alpha);
    o.f0 = float4(f0, v.alpha);
    o.metallic = float4(v.metallic, 0.0f, 0.0f, v.alpha);
    return o;
}
