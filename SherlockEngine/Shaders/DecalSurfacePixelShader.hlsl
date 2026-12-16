// 디퍼드 데칼 노멀·거칠기 드로우 PS (docs/features/decal/decal-plan.html 3.8, 3단계).
// 색 드로우 (DecalPixelShader.hlsl) 가 모두 끝난 뒤 같은 패스에서 노멀·거칠기를 바꾸는 데칼만 그림.
// 블렌딩 없이 덮어씀 — GB1·GB2.a 는 하드웨어 블렌딩으로 섞을 수 없어서
// (거칠기는 GB2 의 알파 칸이라 값과 무게를 한 알파에 담을 수 없음)
// 데칼 전의 복사본 (t26·t33) 을 읽어 셰이더에서 섞음.
//
// 4 장 패스의 타깃 순서 = GB0, GB2, GB3, GB1 (색 드로우 PS 의 SV_Target0~2 가 그대로 GB0·GB2·GB3 에 가게).
// 타깃별 쓰기 마스크:
//   SV_Target0 GB0  쓰지 않음           (마스크 0)
//   SV_Target1 GB2  a  = 거칠기         (마스크 A)
//   SV_Target2 GB3  쓰지 않음           (마스크 0)
//   SV_Target3 GB1  xy = 셰이딩 노멀    (마스크 RG — zw 의 기하 노멀은 바탕 값)
// 겹친 데칼: 모두 같은 복사본을 읽으므로 뒤에 그린 데칼이 앞 데칼의 노멀·거칠기를 덮음 (섞이지 않음, 계획 3.8).
#include "Decal.hlsli"

struct DecalSurfaceOutput
{
    float4 gbuffer0 : SV_Target0;
    float4 gbuffer2 : SV_Target1;
    float4 gbuffer3 : SV_Target2;
    float4 gbuffer1 : SV_Target3;
};

DecalSurfaceOutput PS_DecalSurface(float4 position : SV_POSITION)
{
    const DecalPixel d = LoadDecalPixel(position);
    const int2 pixel = int2(position.xy);
    const float4 baseNormals = decalSceneGBuffer1.Load(int3(pixel, 0));   // 복사본: xy = 셰이딩 노멀, zw = 기하 노멀
    const float baseRoughness = decalSceneRoughness.Load(int3(pixel, 0));
    const float3 baseNormal = DecodeOct(baseNormals.xy);

    // 데칼의 값 (색 드로우와 같은 표본·젖음). 불투명도도 색 드로우와 같은 α
    const DecalSurfaceValues v = EvaluateDecalSurface(d);
    const float3 Ng = d.geometricNormal;
    const float wet = RainWetAmount(d.worldPosition, Ng);
    const float puddle = RainPuddle(d.worldPosition, Ng.y, wet);

    // 데칼 노멀 맵 → 월드. 탄젠트 프레임은 평면 메시 (Mesh::CreatePlane) 와 같은 규칙:
    // T = +u = 데칼 X 축, B = +v = 데칼 −Z 축. Ng 에 붙임
    float3 tangentNormal = decalNormalTexture.SampleLevel(decalSampler, d.uv, d.lod + decalLodOffset.x).xyz * 2.0f - 1.0f;
    tangentNormal.xy *= decalSurface.z;
    const float3 axisX = normalize(decalToWorld[0].xyz);
    const float3 T = SafeNormalize(axisX - Ng * dot(Ng, axisX), float3(1.0f, 0.0f, 0.0f));
    const float3 B = cross(Ng, T);
    float3 decalNormal = SafeNormalize(tangentNormal.x * T + tangentNormal.y * B + tangentNormal.z * Ng, Ng);
    // 스페큘러 AA 는 데칼 거칠기에만
    // (바탕 거칠기는 G-buffer 패스에서 이미 받음 — 섞은 값에 다시 걸면 두 번 들어감). 미분은 물결 전 노멀로
    const float3 normalDdx = ddx(decalNormal);
    const float3 normalDdy = ddy(decalNormal);
    // 젖음 물결은 데칼 노멀에 먼저 입힘 — 섞은 결과에 입히면 바탕 노멀에 이미 든 물결이 두 번 들어감 (계획 3.5)
    decalNormal = ApplyWetNormal(decalNormal, Ng, d.worldPosition, wet, puddle);
    float decalRoughness = v.roughness;
    if (shadowExtra.y > 0.0f)
    {
        decalRoughness = SpecularAntiAliasing(decalRoughness, normalDdx, normalDdy, 1.0f - puddle);
    }

    const uint flags = (uint)round(decalSurface.w);
    const float3 normal = (flags & 1u) ? SafeNormalize(lerp(baseNormal, decalNormal, v.alpha), baseNormal) : baseNormal;
    const float roughness = (flags & 2u) ? lerp(baseRoughness, decalRoughness, v.alpha) : baseRoughness;
    if (!d.valid || v.alpha <= 0.0f)
    {
        discard;
    }
    DecalSurfaceOutput o;
    o.gbuffer0 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    o.gbuffer2 = float4(0.0f, 0.0f, 0.0f, roughness);
    o.gbuffer3 = float4(0.0f, 0.0f, 0.0f, 0.0f);
    o.gbuffer1 = float4(EncodeOct(normal), baseNormals.zw);
    return o;
}
