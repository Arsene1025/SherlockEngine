// 인스턴싱 변형 (그림자·비 차폐).
// (docs/features/rhi-features/rhi-features-plan.html 3단계)
// 본문은 ShadowVertexShader.hlsl 그대로이고, INSTANCED 를 정의해서
// 오브젝트 행렬을 b1 대신 t21[인스턴스 번호] 에서 읽음 (Mesh.hlsli 의 LoadObjectMatrices).
// 입력에 슬롯 1 의 INSTANCE 가 붙음.
#define INSTANCED
#include "ShadowVertexShader.hlsl"
