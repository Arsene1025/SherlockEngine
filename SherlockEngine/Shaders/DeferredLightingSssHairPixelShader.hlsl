// 디퍼드 라이팅의 피부 SSS + 머리카락 변형 (stage5-plan 3.7).
// 피부·머리카락이 함께 있는 프레임 — 출력 둘, 머리카락 픽셀의 sssDiffuse 는 0.
#define SHERLOCK_SSS_SPLIT
#define SHERLOCK_HAIR_DEFERRED
#include "DeferredLightingPixelShader.hlsl"
