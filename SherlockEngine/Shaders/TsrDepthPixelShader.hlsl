#include "Tsr.hlsli"

// TSR 출력 크기 깊이 (렌더 스케일 < 1, docs/features/tsr/tsr-plan.html 4단계).
// 출력 픽셀 가운데에 표본이 가장 가까운 렌더 픽셀의 깊이를 SV_Depth 로 씀 → 출력 크기 D24S8.
// 외곽선·World 캔버스·낙뢰·피사계 심도·모션 블러가 출력 크기에서 읽음. 깊이 테스트 Always.
float PS_TsrDepth(float4 position : SV_POSITION) : SV_Depth
{
    const float2 uv = position.xy / tsrSize.zw;
    const int2 ri = clamp(int2(floor(uv * tsrSize.xy + tsrJitter.xy)), int2(0, 0), TsrRenderMax());
    return tsrDepth.Load(int3(ri, 0));
}
