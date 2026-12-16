#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include <concepts>           // C++20: std::derived_from
#include <memory>
#include <string>
#include <vector>
#include "Scene/Transform.h"
#include "Scene/Behaviour.h"
#include "Core/RenderRevision.h"   // 구조 번호 (그리기 목록 캐시, docs/features/draw-list-cache/draw-list-cache-plan.html)

class Mesh;
struct Material;

// 씬의 물체 하나.
// Transform 값 하나, 그릴 메시·재질에 대한 참조, 컴포넌트(Behaviour) 목록을 가짐.
//
// GPU 자원은 갖지 않음.
// 메시 → 정점/인덱스 버퍼, 재질 → 상수버퍼/ResourceSet 대응은 Renderer의 캐시가 관리함.
// (rendering-analysis D3: Scene은 CPU 데이터, GPU 자원은 Renderer 측 캐시)
// 재질은 Scene이 unique_ptr 로, 메시는 shared_ptr<const Mesh> 로 소유하므로 포인터가 바뀌지 않음.
//
// 메시가 서브메시 여러 개(재질 슬롯)를 가지면 슬롯마다 재질을 둠.
// 슬롯에 재질이 없으면 오브젝트의 기본 재질(material)을 쓰고,
// 그것도 없으면 Renderer 의 기본 재질을 씀.
//
// Scene 이 GameObject 도 unique_ptr 로 소유함 (이전에는 값 벡터였음).
// 컴포넌트가 소유자 포인터를 들고 있기 때문.
//
// 부모-자식 계층.
// Transform 은 부모 기준 로컬 값이고, 월드 행렬 = local × parent.world 를 GetWorldMatrix 가 재귀로 만듦.
// 소유는 여전히 Scene 의 평면 벡터가 하고(인덱스 선택·순회는 그대로),
// 부모/자식 포인터는 비소유 링크임 — 주소가 안정적인 것은 11-C 의 unique_ptr 전환 덕분.
// 부모를 지우면 자식도 함께 지워짐(Scene::RemoveObject, 유니티와 같음).
class SHERLOCK_API GameObject
{
public:
	GameObject() = default;
	GameObject(const Mesh* mesh, const Material* material, const char* name)
		: mesh(mesh)
		, material(material)
		, name(name ? name : "")
	{}
	GameObject(const GameObject&) = delete;
	GameObject& operator=(const GameObject&) = delete;

	Transform& GetTransform() { return transform; }
	const Transform& GetTransform() const { return transform; }

	const Mesh* GetMesh() const { return mesh; }
	// 메시·재질·슬롯 재질·컴포넌트를 바꾸는 함수는 구조 번호를 올림 (렌더러가 그리기 목록을 다시 만듦).
	void SetMesh(const Mesh* value) { mesh = value; RenderRevision::BumpStructure(); }

	const Material* GetMaterial() const { return material; }   // nullptr이면 Renderer의 기본 재질
	void SetMaterial(const Material* value) { material = value; RenderRevision::BumpStructure(); }

	// 서브메시 재질 슬롯. 비어 있으면 모든 서브메시가 material 을 씀.
	void SetSlotMaterials(std::vector<const Material*>&& slots) { slotMaterials = std::move(slots); RenderRevision::BumpStructure(); }
	const std::vector<const Material*>& GetSlotMaterials() const { return slotMaterials; }
	const Material* GetMaterialForSlot(uint32_t slot) const
	{
		if (slot < slotMaterials.size() && slotMaterials[slot] != nullptr) return slotMaterials[slot];
		return material;
	}

	const std::string& GetName() const { return name; }
	void SetName(const std::string& value) { name = value; }   // 배치한 모델에 번호가 붙은 이름을 줄 때 사용

	// ---- 계층 ----
	GameObject* GetParent() { return parent; }
	const GameObject* GetParent() const { return parent; }
	const std::vector<GameObject*>& GetChildren() const { return children; }
	bool IsDescendantOf(const GameObject* ancestor) const;   // 자기 자신은 포함하지 않음
	// 부모를 바꿈. nullptr 이면 루트로. keepWorld 가 참이면 월드 자세가 유지되도록 로컬 값을 다시 계산함
	// (유니티 SetParent(parent, worldPositionStays=true)). 자기 자신이나 자기 자손을 부모로 지정하면 false 를
	// 돌려주고 아무것도 하지 않음.
	bool SetParent(GameObject* newParent, bool keepWorld = true);
	// 부모 안에서의 순서 (Hierarchy 표시 순서 = UI 그리는 순서). 루트는 0 을 돌려주고 SetSiblingIndex 는 아무것도
	// 하지 않음 (루트 순서는 Scene 의 오브젝트 배열 순서). index 가 범위를 넘으면 끝으로.
	size_t GetSiblingIndex() const;
	void SetSiblingIndex(size_t index);

	// 월드 행렬 = local × parent.world (재귀). 부모가 없으면 로컬 행렬 그대로. 렌더러·기즈모·픽킹·카메라가 씀.
	DirectX::XMMATRIX GetWorldMatrix() const;
	DirectX::XMMATRIX GetParentWorldMatrix() const;   // 부모가 없으면 단위행렬
	DirectX::XMFLOAT3 GetWorldPosition() const;
	// 월드 기준 자세 지정: 부모 월드의 역행렬을 곱해 로컬로 바꿔 저장함. 부모 스케일이 비균등하면 분해가 근사가 됨.
	bool SetWorldMatrix(const DirectX::XMMATRIX& world);
	void SetWorldPosition(const DirectX::XMFLOAT3& position);
	bool SetWorldRotation(const DirectX::XMMATRIX& rotation);   // 순수 회전 행렬. 위치·스케일은 유지

	// ---- 컴포넌트 ----
	Behaviour& AddBehaviour(std::unique_ptr<Behaviour> behaviour)
	{
		behaviour->Attach(this);
		behaviours.push_back(std::move(behaviour));
		RenderRevision::BumpStructure();
		return *behaviours.back();
	}
	Behaviour* AddBehaviour(const std::string& typeName)   // 레지스트리에 등록된 이름으로 추가함. 모르는 이름이면 nullptr
	{
		std::unique_ptr<Behaviour> created = BehaviourRegistry::Create(typeName);
		if (!created) return nullptr;
		return &AddBehaviour(std::move(created));
	}
	void RemoveBehaviour(size_t index)
	{
		if (index < behaviours.size())
		{
			behaviours.erase(behaviours.begin() + index);
			RenderRevision::BumpStructure();
		}
	}
	std::vector<std::unique_ptr<Behaviour>>& GetBehaviours() { return behaviours; }
	const std::vector<std::unique_ptr<Behaviour>>& GetBehaviours() const { return behaviours; }
	// C++20: T 는 Behaviour 파생 클래스여야 함 (std::derived_from 콘셉트). 이전에는 무엇이든 받아
	// dynamic_cast 가 항상 nullptr 를 돌려주는 조용한 실수가 가능했음. 지금은 GetBehaviour<Transform>() 같은
	// 호출이 컴파일되지 않음.
	template <std::derived_from<Behaviour> T> T* GetBehaviour()
	{
		for (auto& b : behaviours)
		{
			if (T* typed = dynamic_cast<T*>(b.get())) return typed;
		}
		return nullptr;
	}
	template <std::derived_from<Behaviour> T> const T* GetBehaviour() const
	{
		for (const auto& b : behaviours)
		{
			if (const T* typed = dynamic_cast<const T*>(b.get())) return typed;
		}
		return nullptr;
	}

	// 레지스트리에 없는 타입이라 만들지 못한 컴포넌트의 원본 JSON (유니티의 "Missing Script").
	// 스크립트 DLL 을 아직 빌드하지 않았거나 올리지 못했을 때 씬을 열면 여기에 남고, 씬을 저장하면 그대로
	// 다시 써서 값을 잃지 않음. 핫리로드는 씬을 문자열로 저장했다가 다시 읽으므로, 새 DLL 이 그 타입을
	// 등록했으면 그때 진짜 컴포넌트로 되살아남 (목록의 끝에 붙음).
	std::vector<std::string>& GetMissingComponents() { return missingComponents; }
	const std::vector<std::string>& GetMissingComponents() const { return missingComponents; }

	// 안정 ID. Scene::AddObject 가 부여하고 씬 파일에 저장됨 (0 = 아직 없음).
	// 포인터·인덱스와 달리 Stop·스크립트 다시 올리기·씬 불러오기·되돌리기를 거쳐도 같은 오브젝트를 가리킴.
	// 되돌리기 이력, 에디터 선택, 지연 Destroy, 프리팹 인스턴스가 이것으로 오브젝트를 찾음.
	uint64_t GetId() const { return id; }
	void SetId(uint64_t value) { id = value; }   // Scene 만 부름 (AddObject, SetObjectId). 직접 바꾸면 유일성과 Scene 의 ID 표가 깨짐

	// 프리팹 인스턴스의 루트면 그 프리팹 경로 (Assets 기준, 비면 아님). 표시와 저장만 함 (오버라이드·되돌리기
	// 연동은 없음)
	const std::string& GetPrefabSource() const { return prefabSource; }
	void SetPrefabSource(const std::string& value) { prefabSource = value; }

	// 지연 파괴 표시 (Scene::Destroy). 표시된 오브젝트는 그 프레임의 남은 Update 를 받지 않고, 프레임 끝에
	// Scene 이 지움.
	bool IsMarkedForDestroy() const { return markedForDestroy; }
	void MarkForDestroy() { markedForDestroy = true; }

	// ---- 스키닝 ----
	// 스키닝 메시의 조인트 행렬 팔레트: palette[j] = 역바인드[j] · 조인트 월드[j] · (메시 노드 월드)⁻¹ (행벡터 관례).
	// 이 행렬로 정점을 변환하면 오브젝트 로컬(= 메시 노드 공간) 안에서 스킨된 위치가 나오고,
	// 그 뒤 오브젝트 월드 행렬이 곱해짐.
	// 재생 중에는 Animator 가 프레임마다 채우고,
	// 그 밖(편집 모드 등)에는 ApplyRestSkinPoses 가 모델의 기본 자세로 채움 (Scene/SkinPose.h).
	// 모델 정보를 못 찾아 끝내 비어 있을 때만 Renderer 가 단위행렬을 씀
	// (정점이 메시 공간 그대로 그려지므로 모델 크기에 따라 안 보일 수 있음).
	const std::vector<DirectX::XMFLOAT4X4>& GetSkinPalette() const { return skinPalette; }
	void SetSkinPalette(std::vector<DirectX::XMFLOAT4X4>&& palette) { skinPalette = std::move(palette); }

	// 디버그 표시용 스켈레톤 포즈. Animator 가 프레임마다 채움.
	// jointToObject[j] = 조인트 j 의 오브젝트 로컬(메시 노드 공간) 변환이라
	// 월드 변환은 jointToObject[j] · GetWorldMatrix().
	// parent[j] = 부모 조인트 번호 (조인트 목록 안에 없으면 -1).
	struct SkeletonPose
	{
		std::vector<DirectX::XMFLOAT4X4> jointToObject;
		std::vector<int> parent;
	};
	const SkeletonPose& GetSkeletonPose() const { return skeletonPose; }
	void SetSkeletonPose(SkeletonPose&& pose) { skeletonPose = std::move(pose); }

	// ---- Scene 이 호출함 ----
	// 계층에서 떼어냄: 부모의 children 에서 빠지고 자식들의 parent 를 끊음 (자식은 루트가 됨). 소멸자에서는 하지 않음 —
	// Scene::Clear 가 벡터를 통째로 지울 때 이미 죽은 부모를 건드리게 되기 때문. RemoveObject 가 지우기 직전에 호출함.
	void DetachFromHierarchy();

private:
	Transform transform;
	const Mesh* mesh = nullptr;
	const Material* material = nullptr;
	std::vector<const Material*> slotMaterials;
	std::string name;
	std::vector<std::unique_ptr<Behaviour>> behaviours;
	std::vector<std::string> missingComponents;   // JSON 문자열
	GameObject* parent = nullptr;                 // 비소유. 소유는 Scene 의 벡터
	std::vector<GameObject*> children;            // 비소유. Hierarchy 표시 순서
	// 멤버는 끝에만 덧붙임: 인라인 접근자(GetTransform 등)를 쓰는 이미 빌드된 스크립트 DLL 이 옛 오프셋
	// 그대로 동작함 (ABI 호환).
	uint64_t id = 0;
	std::string prefabSource;
	bool markedForDestroy = false;
	std::vector<DirectX::XMFLOAT4X4> skinPalette;   // 위 스키닝 절 참고
	SkeletonPose skeletonPose;
};
