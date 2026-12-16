#include "Mesh.hlsli"
#include "Material.hlsli"

VSOutput VS_Main(VSInput vsInput)
{
    VSOutput vsOutput = (VSOutput)0;

    // 행벡터 곱 mul(v, M). C++가 행렬을 전치해서 올렸으므로 이 순서가 맞음.
    // 오브젝트 행렬: 일반 변형은 b1,
    // 인스턴스 변형(BasicInstancedVertexShader, INSTANCED)은 t21[인스턴스 번호] (Mesh.hlsli)
    const ObjectMatrices object = LoadObjectMatrices(INSTANCE_INDEX(vsInput));
    const float4 localPosition = float4(vsInput.position, 1.0f);
    const float4 worldPosition = mul(localPosition, object.world);

    vsOutput.position = mul(worldPosition, viewProj);
    vsOutput.worldPosition = worldPosition.xyz;
    // 속도: 이번 위치와 지난 프레임 위치를 지터 없는 행렬로 (지터는 래스터화 위치에만)
    vsOutput.currClip = mul(worldPosition, unjitteredViewProj);
    vsOutput.prevClip = mul(mul(localPosition, object.prevWorld), prevUnjitteredViewProj);
    vsOutput.col = vsInput.col;
    vsOutput.uv = vsInput.uv * uvScale;
    // 노멀은 (W⁻¹)ᵀ 로 변환함. 그래야 비균등 스케일에서도 표면과 수직을 유지함.
    vsOutput.normal = normalize(mul(float4(vsInput.normal, 0.0f), object.worldInvTranspose).xyz);
    // 탄젠트는 표면 "위"의 방향이므로 월드 행렬로 변환함 (방향 벡터, w = 0).
    // 손잡이(w)는 월드 행렬이 반사(행렬식 < 0)이면 뒤집음.
    vsOutput.tangent = float4(normalize(mul(float4(vsInput.tangent.xyz, 0.0f), object.world).xyz), TangentHandedness(vsInput.tangent.w, object.world));
#ifdef LOD_FADE
    vsOutput.lodFade = LodFadeFromInstance(vsInput.instanceIndex);   // 메시 LOD 크로스페이드 (BasicLodFadeVertexShader)
#endif
    return vsOutput;
}
