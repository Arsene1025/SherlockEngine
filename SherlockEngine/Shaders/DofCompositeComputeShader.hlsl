#include "Dof.hlsli"

// 피사계 심도 ⑤ 합성 (docs/features/dof/dof-plan.html 3.5).
// 전체 해상도 픽셀마다 자기 깊이로 CoC 반경 r 을 다시 계산함
// (반해상도 값을 쓰면 초점 맞은 가는 물체의 경계가 반해상도 계단이 됨).
//
// 뒤: 색 = lerp(원래 색, 뒤 필드, saturate(r − 0.5)) — 반경 0.5 px 까지는 원래 색, 1.5 px 부터 뒤 필드.
// 앞: 색 = 색 × (1 − α) + 앞 필드 rgb (α 를 곱해 둔 값).
// 반해상도 필드는 Load 네 번으로 직접 쌍선형 보간함 (컴퓨트 레이아웃에 샘플러가 없음).
//
// 디버그 뷰 23 (b0 debugParams.x):
// R = 앞 반경 / 64, B = 뒤 반경 / 64, G = 허용 CoC 반경 안이면 0.5, 아니면 원래 밝기 × 0.2.
// 톤 패스가 디버그 뷰에서 saturate(hdr) 만 하므로 스크린샷의 sRGB 값을 선형으로 되돌려 × 64 하면 반경 (픽셀) 이 됨.
//
//   t13 : hdr,        t23 : 깊이,  t40 : 앞 필드,  t41 : 뒤 필드
//   t42 : 초점 버퍼,  u0 : post.temp (전체 해상도 RGBA16F, 결과는 RenderDof 가 hdr 로 복사함)

Texture2D<float4> dofInput : register(t13);
Texture2D<float> dofDepth : register(t23);
Texture2D<float4> dofNearIn : register(t40);
Texture2D<float4> dofFarIn : register(t41);
StructuredBuffer<float4> dofFocusIn : register(t42);
RWTexture2D<float4> dofOut : register(u0);

float4 LoadHalfBilinear(Texture2D<float4> source, float2 halfPixel)
{
    const int2 maxCoord = int2(dofSize.zw) - 1;
    const float2 base = floor(halfPixel);
    const float2 t = halfPixel - base;
    const int2 c = int2(base);
    const float4 a = source.Load(int3(clamp(c, int2(0, 0), maxCoord), 0));
    const float4 b = source.Load(int3(clamp(c + int2(1, 0), int2(0, 0), maxCoord), 0));
    const float4 d = source.Load(int3(clamp(c + int2(0, 1), int2(0, 0), maxCoord), 0));
    const float4 e = source.Load(int3(clamp(c + int2(1, 1), int2(0, 0), maxCoord), 0));
    return lerp(lerp(a, b, t.x), lerp(d, e, t.x), t.y);
}

[numthreads(8, 8, 1)]
void CS_DofComposite(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= (uint)dofSize.x || id.y >= (uint)dofSize.y) return;

    const float4 sharp = dofInput.Load(int3(id.xy, 0));
    const float radius = DofCocRadius(DofViewDepth(dofDepth.Load(int3(id.xy, 0))), dofFocusIn[0].x);

    if (debugParams.x > 22.5f)
    {
        const float green = abs(radius) <= dofMode.z ? 0.5f : DofLuma(sharp.rgb) * 0.2f;
        dofOut[id.xy] = float4(max(-radius, 0.0f) / 64.0f, green, max(radius, 0.0f) / 64.0f, 1.0f);
        return;
    }

    const float2 halfPixel = (float2(id.xy) + 0.5f) * 0.5f - 0.5f;
    const float4 nearField = LoadHalfBilinear(dofNearIn, halfPixel);
    const float4 farField = LoadHalfBilinear(dofFarIn, halfPixel);
    float3 color = lerp(sharp.rgb, farField.rgb, saturate(radius - 0.5f));
    color = color * (1.0f - saturate(nearField.a)) + nearField.rgb;
    dofOut[id.xy] = float4(color, sharp.a);
}
