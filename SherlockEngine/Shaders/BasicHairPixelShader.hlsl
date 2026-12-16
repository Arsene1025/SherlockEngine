// 머리카락 포워드 PS (docs/features/character-materials/character-materials-plan.html 4.8, Shaders/Hair.hlsli).
// BasicPixelShader 그대로에 알파 문턱값(디더)과 조명 호출만 머리카락 함수로 바꿈 —
// 알파 컷아웃·디졸브·강조·unlit·디버그 뷰는 기본 PS 와 같이 씀.
#define SHERLOCK_HAIR
#include "BasicPixelShader.hlsl"
