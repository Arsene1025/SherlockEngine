#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"
#include <string>
#include <DirectXMath.h>

class GameObject;

// 데칼 모양 (docs/features/decal/decal-plan.html 6단계).
// 배치 데칼 (Decal) 과 런타임 풀 (DecalPool) 이 함께 상속함 —
// 씬 파일 키와 기본값은 두 컴포넌트가 같음 (풀만 생성자에서 size 를 작게 바꿈).
// ReflectDecalLook 이 두 컴포넌트의 Reflect 에서 같은 순서로 필드를 엶.
struct DecalLook
{
	// 텍스처 (TextureCache::Load2D 이름 규칙). 빈 이름: 기본색·금속성-거칠기는 흰색, 노멀은 평평한 노멀.
	std::string baseColorTexture;           // sRGB. rgb = 색, a = 불투명도 마스크
	std::string normalTexture;              // 탄젠트 공간 노멀 (선형). 3단계부터 씀
	std::string metallicRoughnessTexture;   // glTF 와 같이 G = 거칠기, B = 금속성 (선형)

	DirectX::XMFLOAT3 size = { 1.0f, 0.5f, 1.0f };            // 상자 크기 (m). y 가 투영 깊이
	DirectX::XMFLOAT4 color = { 1.0f, 1.0f, 1.0f, 1.0f };     // rgb = 기본색 배율 (선형), a = 불투명도
	float metallic = 0.0f;                                    // 금속성 텍스처 (B) 에 곱함. [0, 1]
	float roughness = 0.5f;                                   // 거칠기 텍스처 (G) 에 곱함. [0, 1]
	float normalStrength = 1.0f;                              // 노멀 맵 xy 배율. [0, 2]
	bool affectColor = true;                                  // 알베도·F0·금속성 묶음을 바꿈
	bool affectNormal = true;                                 // 셰이딩 노멀을 바꿈 (노멀 텍스처가 있을 때만 의미)
	bool affectRoughness = true;                              // 거칠기를 바꿈
	float angleFadeStart = 60.0f;                             // 면 노멀과 데칼 위쪽 축의 각 (도). 이보다 작으면 무게 1
	float angleFadeEnd = 80.0f;                               // 이보다 크면 무게 0 (벽에 늘어난 줄무늬·뒷면을 막음)
	float edgeFade = 0.1f;                                    // 투영 깊이 끝 페이드 (상자 깊이의 비율, 위아래 각각). [0, 0.5]
	DirectX::XMFLOAT2 uvTiling = { 1.0f, 1.0f };              // 텍스처 반복
	DirectX::XMFLOAT2 uvOffset = { 0.0f, 0.0f };              // 텍스처 이동
	int sortOrder = 0;                                        // 작은 것부터 그림 (큰 것이 위)
};
SHERLOCK_API void ReflectDecalLook(PropertyVisitor& visitor, DecalLook& look);

// 디퍼드 데칼 (docs/features/decal/decal-plan.html).
// 상자 안에 든 불투명 표면의 G-buffer 에 텍스처를 덧칠함.
//
// 상자 = 이 오브젝트의 위치·회전 + size (오브젝트 스케일의 절댓값을 곱함).
// 투영 방향은 데칼의 −Y — 회전 없이 놓으면 바닥에 위에서 찍힘.
// 데칼 좌표 local 은 상자를 −0.5 … 0.5 정육면체로 편 좌표이고,
// UV = (local.x + 0.5, 0.5 − local.z) 이며 텍스처 위쪽이 +Z 임.
//
// 렌더러 (Graphics/RendererDecal.cpp) 가 G-buffer 패스 바로 뒤에 상자를 그려
// GB0·GB2·GB3 (알베도·F0·금속성) 을 섞고, 노멀·거칠기는 G-buffer 복사본을 읽어 덮어씀.
// 포워드 재질 (블렌딩·unlit·투과) 과 피부·머리카락에는 묻지 않음.
//
// 이 컴포넌트는 값만 들고 있음 (Update 없음).
// 재생 중에 자주 생기는 자국 (총자국) 은 DecalPool (Scene/DecalPool.h) 을 씀.
class SHERLOCK_API Decal : public Behaviour, public DecalLook
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;

	struct Box
	{
		DirectX::XMFLOAT4X4 decalToWorld;   // 단위 정육면체 (−0.5 … 0.5) → 월드 (행 벡터, 크기·회전·위치)
		DirectX::XMFLOAT4X4 worldToDecal;   // 그 역
		DirectX::XMFLOAT3 axis[3];          // 상자 축 X·Y·Z 의 월드 단위 벡터 (Y = 데칼 위쪽, 투영은 −Y)
		DirectX::XMFLOAT3 extent;           // 축마다 상자 길이 (m) = size × |스케일|
		DirectX::XMFLOAT3 center;           // 월드 중심
	};
	// 렌더러 (상수·컬링) 와 에디터 (상자 그리기) 가 같이 씀.
	// size 를 축마다 [0.01, 100] m 로 자른 뒤 오브젝트 스케일을 곱함.
	Box ComputeBox(const GameObject& owner) const;
	// 회전 행렬 (행 = 상자 축 X·Y·Z, 단위 벡터) · 중심 · 축마다 길이로 상자를 만듦.
	// ComputeBox 와 DecalPool::Spawn 이 씀.
	static Box MakeBox(DirectX::FXMMATRIX rotation, const DirectX::XMFLOAT3& center, const DirectX::XMFLOAT3& extent);
};
