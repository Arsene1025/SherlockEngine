// 메시 LOD 크로스페이드 변형
// (메인·G-buffer, docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html 2단계).
// 인스턴싱 변형(INSTANCED)에 LOD_FADE 를 더한 것 —
// 스트림 번호의 위 비트에서 진행도를 꺼내 PS 로 넘기고, 아래 비트만 t21 번호로 씀 (LodFade.hlsli).
#define INSTANCED
#define LOD_FADE
#include "BasicVertexShader.hlsl"
