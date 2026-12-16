// 디퍼드 데칼 복사 PS (docs/features/decal/decal-plan.html 3.8, 3단계).
// RHI 에 텍스처 복사가 없어 풀스크린 삼각형 (ScreenVS) 으로 복사함.
// 노멀·거칠기 데칼이 보이는 뷰에서 데칼 패스 전에 한 번:
//   GB1 → decalNormalCopy (RGBA16F 그대로), GB2.a → decalRoughCopy (R8_UNORM).
// 셋 (Layout_DecalCopy): t26 GB1, t27 GB2.
Texture2D<float4> decalCopyGBuffer1 : register(t26);
Texture2D<float4> decalCopyGBuffer2 : register(t27);

struct DecalCopyOutput
{
    float4 normals : SV_Target0;
    float roughness : SV_Target1;
};

DecalCopyOutput PS_DecalCopy(float4 position : SV_POSITION)
{
    const int3 pixel = int3(int2(position.xy), 0);
    DecalCopyOutput o;
    o.normals = decalCopyGBuffer1.Load(pixel);
    o.roughness = decalCopyGBuffer2.Load(pixel).a;
    return o;
}
