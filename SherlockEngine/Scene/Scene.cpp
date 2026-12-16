#include "pch.h"
#include "Scene/Scene.h"
#include "Core/RenderRevision.h"
#include "Scene/Camera.h"
#include "Core/Log.h"
#include "Graphics/Mesh.h"
#include "Graphics/Model.h"
#include "Scene/SceneSerializer.h"
#include "UI/UISystem.h"
#include <algorithm>
#include <cmath>
#include <unordered_set>

using namespace DirectX;   // 이 파일 안에서만

Scene::Scene()
{
}

Scene::~Scene()
{
}

Mesh* Scene::AddMesh(Mesh&& mesh)
{
	return AddMesh(std::move(mesh), MeshSource{});
}

Mesh* Scene::AddMesh(Mesh&& mesh, const MeshSource& source)
{
	// 씬이 만든 메시. 돌려주는 포인터는 호출자가 방금 넘긴 메시라 non-const 로 줌 (보관은 const 로 함).
	std::shared_ptr<Mesh> owned = std::make_shared<Mesh>(std::move(mesh));
	Mesh* raw = owned.get();
	m_meshes.push_back(std::move(owned));
	m_meshSources.push_back(source);
	return raw;
}

const Mesh* Scene::AddSharedMesh(std::shared_ptr<const Mesh> mesh, const MeshSource& source)
{
	if (mesh == nullptr) return nullptr;
	m_meshes.push_back(std::move(mesh));
	m_meshSources.push_back(source);
	return m_meshes.back().get();
}

const MeshSource* Scene::GetMeshSource(const Mesh* mesh) const
{
	for (size_t i = 0; i < m_meshes.size(); ++i)
	{
		if (m_meshes[i].get() == mesh) return i < m_meshSources.size() ? &m_meshSources[i] : nullptr;
	}
	return nullptr;
}

void Scene::SetMeshLod(const Mesh* nearMesh, const Mesh* farMesh, float distance, float fadeBand)
{
	RenderRevision::BumpStructure();   // 렌더러가 그리기 목록을 다시 만들 때 LOD 연결을 읽음
	const auto found = std::find_if(m_meshLods.begin(), m_meshLods.end(), [&](const MeshLod& lod) { return lod.nearMesh == nearMesh; });
	if (nearMesh == nullptr || farMesh == nullptr || farMesh == nearMesh || !(distance > 0.0f))
	{
		if (found != m_meshLods.end())
		{
			m_meshLods.erase(found);
		}
		return;
	}
	fadeBand = fadeBand > 0.0f ? fadeBand : 0.0f;   // NaN 도 0
	if (found != m_meshLods.end())
	{
		found->farMesh = farMesh;
		found->distance = distance;
		found->fadeBand = fadeBand;
		return;
	}
	m_meshLods.push_back(MeshLod{ .nearMesh = nearMesh, .farMesh = farMesh, .distance = distance, .fadeBand = fadeBand });
}

void Scene::AddModelImages(const Model& model)
{
	for (const ModelImage& image : model.images)
	{
		if (m_images.find(image.name) != m_images.end()) continue;   // 같은 모델을 다시 놓는 경우
		AddImage(image.name, image.encoded);                         // 바이트는 복사하지 않고 모델(AssetManager 캐시)과 함께 소유함
	}
}

MeshSource MeshSource::Sphere(float radius, uint32_t slices, uint32_t stacks, const XMFLOAT4& color)
{
	MeshSource s;
	s.type = Type::Sphere;
	s.params[0] = radius;
	s.a = slices;
	s.b = stacks;
	s.color = color;
	return s;
}
MeshSource MeshSource::Cube(float size, const XMFLOAT4& color)
{
	MeshSource s;
	s.type = Type::Cube;
	s.params[0] = size;
	s.color = color;
	return s;
}
MeshSource MeshSource::Plane(float width, float depth, uint32_t m, uint32_t n, const XMFLOAT4& color, float spacingGrowth)
{
	MeshSource s;
	s.type = Type::Plane;
	s.params[0] = width;
	s.params[1] = depth;
	s.params[2] = spacingGrowth;   // Mesh::CreatePlane 의 간격 증가 (씬 파일 params[2], 0 = 균일)
	s.a = m;
	s.b = n;
	s.color = color;
	return s;
}
MeshSource MeshSource::Cylinder(float bottom, float top, float height, uint32_t slices, uint32_t stacks, const XMFLOAT4& color)
{
	MeshSource s;
	s.type = Type::Cylinder;
	s.params[0] = bottom;
	s.params[1] = top;
	s.params[2] = height;
	s.a = slices;
	s.b = stacks;
	s.color = color;
	return s;
}
MeshSource MeshSource::FromModel(const std::wstring& path, uint32_t meshIndex)
{
	MeshSource s;
	s.type = Type::Model;
	s.modelPath = path;
	s.meshIndex = meshIndex;
	return s;
}
bool MeshSource::CreatePrimitive(Mesh& out) const
{
	switch (type)
	{
	case Type::Sphere:   out = Mesh::CreateSphere(params[0], a, b, color); return true;
	case Type::Cube:     out = Mesh::CreateCube(params[0], color); return true;
	case Type::Plane:    out = Mesh::CreatePlane(params[0], params[1], a, b, color, params[2]); return true;
	case Type::Cylinder: out = Mesh::CreateCylinder(params[0], params[1], params[2], a, b, color); return true;
	default:             return false;
	}
}

Material* Scene::AddMaterial(const Material& material)
{
	m_materials.push_back(std::make_unique<Material>(material));
	return m_materials.back().get();
}

GameObject& Scene::AddObject(const Mesh* mesh, const Material* material, const char* name)
{
	m_objects.push_back(std::make_unique<GameObject>(mesh, material, name));
	RenderRevision::BumpStructure();   // 오브젝트 추가·삭제·ID 변경은 렌더러의 그리기 목록 캐시를 무효로 함
	GameObject& object = *m_objects.back();
	object.SetId(m_nextId++);   // 안정 ID. 씬 파일에서 읽은 오브젝트는 직렬화가 곧바로 파일의 값으로 바꿈 (SetObjectId)
	m_objectsById[object.GetId()] = &object;
	return object;
}

GameObject* Scene::FindById(uint64_t id)
{
	if (id == 0) return nullptr;
	const auto found = m_objectsById.find(id);
	return found == m_objectsById.end() ? nullptr : found->second;
}

bool Scene::SetObjectId(GameObject& object, uint64_t id)
{
	if (id == 0) return false;
	if (id == object.GetId()) return true;
	if (m_objectsById.find(id) != m_objectsById.end()) return false;   // 다른 오브젝트가 쓰는 ID — 유일성을 지킴
	m_objectsById.erase(object.GetId());
	object.SetId(id);
	RenderRevision::BumpStructure();
	m_objectsById[id] = &object;
	return true;
}

const GameObject* Scene::FindById(uint64_t id) const
{
	return const_cast<Scene*>(this)->FindById(id);
}

GameObject* Scene::FindObject(const std::string& name)
{
	for (auto& object : m_objects)
	{
		if (object->GetName() == name) return object.get();
	}
	return nullptr;
}

void Scene::RemoveObject(size_t index)
{
	if (index >= m_objects.size()) return;
	// 자식도 함께 지움 (유니티와 같음. 언리얼은 떼어 내지만, 여기서 계층은 "묶어서 옮기기" 용도라
	// 함께 지우는 쪽이 자연스러움).
	// 서브트리를 먼저 모으고, 루트를 부모에서 떼어 낸 뒤, 벡터에서 해당 포인터들을 지움.
	// 메시·재질은 씬이 계속 소유함 (다른 오브젝트가 쓰고 있을 수 있음).
	std::unordered_set<GameObject*> doomed;   // 집합: 아래에서 벡터를 한 번만 훑으며 "지울 것인가"를 바로 답함
	const auto collect = [&doomed](GameObject* object, auto& self) -> void
	{
		doomed.insert(object);
		for (GameObject* child : object->GetChildren())
		{
			self(child, self);
		}
	};
	GameObject* root = m_objects[index].get();
	collect(root, collect);
	RenderRevision::BumpStructure();
	// 활성 카메라의 주인이 지워지면 포인터가 dangling 이 되므로 비움
	// (다음 ApplyActiveCamera 가 남은 카메라 중에서 다시 고름).
	for (GameObject* object : doomed)
	{
		for (auto& behaviour : object->GetBehaviours())
		{
			if (behaviour.get() == m_activeCamera)
			{
				m_activeCamera = nullptr;
			}
		}
		m_objectsById.erase(object->GetId());
	}
	root->DetachFromHierarchy();   // 부모의 children 에서 빠짐. 자식 링크도 끊지만 자식들은 아래에서 함께 지워짐
	m_objects.erase(std::remove_if(m_objects.begin(), m_objects.end(), [&doomed](const std::unique_ptr<GameObject>& o)
	{
		return doomed.count(o.get()) != 0;
	}),
					m_objects.end());
	if (doomed.size() > 1)
	{
		Log::Info("오브젝트 삭제: 자식 %zu 개 포함", doomed.size() - 1);
	}
}

void Scene::ClearObjects()
{
	m_activeCamera = nullptr;
	m_destroyPending = false;
	m_objects.clear();
	m_objectsById.clear();
	RenderRevision::BumpStructure();
}

GameObject* Scene::Instantiate(const std::string& prefabPath)
{
	if (m_assets == nullptr)
	{
		Log::Error("Instantiate: 에셋 관리자가 지정되지 않음 (%s)", prefabPath.c_str());
		return nullptr;
	}
	return SceneSerializer::InstantiatePrefab(*this, *m_assets, prefabPath);
}

GameObject* Scene::Instantiate(const std::string& prefabPath, const XMFLOAT3& position, const XMFLOAT3& rotation)
{
	if (m_assets == nullptr)
	{
		Log::Error("Instantiate: 에셋 관리자가 지정되지 않음 (%s)", prefabPath.c_str());
		return nullptr;
	}
	return SceneSerializer::InstantiatePrefab(*this, *m_assets, prefabPath, &position, &rotation);
}

GameObject* Scene::Instantiate(const GameObject& source)
{
	return SceneSerializer::CloneSubtree(*this, source);
}

void Scene::Destroy(GameObject* object)
{
	if (object == nullptr) return;
	if (!m_playing)
	{
		const size_t index = IndexOf(object);
		if (index != SIZE_MAX)
		{
			RemoveObject(index);
		}
		return;
	}
	// 자손까지 표시함: 부모와 함께 지워질 것이므로 남은 Update 도 받지 않게 함.
	const auto mark = [](GameObject* o, auto& self) -> void
	{
		o->MarkForDestroy();
		for (GameObject* child : o->GetChildren())
		{
			self(child, self);
		}
	};
	mark(object, mark);
	m_destroyPending = true;
}

void Scene::FlushDestroyed()
{
	if (!m_destroyPending) return;
	m_destroyPending = false;
	// 표시된 오브젝트 중 부모가 표시되지 않은 것(서브트리 루트)만 지움: 자손은 RemoveObject 가 함께 지움.
	// 지우는 동안 벡터가 바뀌므로 ID 로 기억함.
	std::vector<uint64_t> roots;
	for (const auto& object : m_objects)
	{
		if (object->IsMarkedForDestroy() && (object->GetParent() == nullptr || !object->GetParent()->IsMarkedForDestroy()))
		{
			roots.push_back(object->GetId());
		}
	}
	for (uint64_t id : roots)
	{
		if (GameObject* object = FindById(id))
		{
			RemoveObject(IndexOf(object));
		}
	}
}

PrefabResources* Scene::FindPrefabResources(const std::string& key)
{
	const auto found = m_prefabResources.find(key);
	return found == m_prefabResources.end() ? nullptr : &found->second;
}

PrefabResources& Scene::StorePrefabResources(const std::string& key, PrefabResources&& resources)
{
	return m_prefabResources[key] = std::move(resources);
}

size_t Scene::IndexOf(const GameObject* object) const
{
	for (size_t i = 0; i < m_objects.size(); ++i)
	{
		if (m_objects[i].get() == object) return i;
	}
	return SIZE_MAX;
}

// ------------------------------------------------------------------ 재생

void Scene::BeginPlay(Input* input, Camera* camera, UISystem* ui)
{
	m_playContext = PlayContext{};
	m_playContext.scene = this;
	m_playContext.input = input;
	m_playContext.camera = camera;
	m_playContext.ui = ui;
	if (ui != nullptr)
	{
		ui->BeginPlay();
		ui->PreloadSceneTextures(*this);
	}
	m_savedLens = SavedLens{};
	if (camera != nullptr)
	{
		m_savedLens = SavedLens{ true, camera->IsUsePerspectiveProjection(), camera->GetFovY(), camera->GetOrthoHeight(), camera->GetNearZ(), camera->GetFarZ() };
	}
	m_playing = true;
	for (auto& object : m_objects)
	{
		for (auto& behaviour : object->GetBehaviours())
		{
			behaviour->BeginPlay(&m_playContext);
		}
	}
}

void Scene::Update(float dt)
{
	if (!m_playing) return;
	m_playContext.totalTime += dt;
	m_playContext.cameraDriven = false;
	// 게임 UI 이벤트 (지난 프레임에 계산한 사각형으로 히트 테스트):
	// 버튼 리스너가 오브젝트를 Destroy 해도 아래 FlushDestroyed 가 지움
	if (m_playContext.ui != nullptr && m_playContext.input != nullptr)
	{
		m_playContext.ui->Update(*this, *m_playContext.input, dt);
	}
	// 인덱스로 순회함: 컴포넌트가 재생 중 오브젝트를 추가해도(벡터 재할당) 안전함. 삭제는 순회 중에 하지 말 것.
	for (size_t i = 0; i < m_objects.size(); ++i)
	{
		if (m_objects[i]->IsMarkedForDestroy()) continue;   // Destroy 가 표시한 오브젝트는 프레임 끝에 지워짐
		auto& behaviours = m_objects[i]->GetBehaviours();
		for (size_t b = 0; b < behaviours.size(); ++b)
		{
			Behaviour& behaviour = *behaviours[b];
			if (!behaviour.HasStarted())
			{
				behaviour.BeginPlay(&m_playContext);   // 재생 중 추가된 컴포넌트
				behaviour.MarkStarted();
				behaviour.Start();
			}
			if (behaviour.enabled)
			{
				behaviour.Update(dt);
			}
		}
	}
	FlushDestroyed();        // 이번 프레임에 Destroy 된 오브젝트를 순회가 끝난 지금 지움
	ApplyActiveCamera(dt);   // 모든 컴포넌트가 움직인 뒤 (FollowTarget 이 카메라 오브젝트를 옮긴 뒤) 카메라에 자세를 적용함
}

CameraComponent* Scene::FindActiveCamera()
{
	CameraComponent* best = nullptr;
	for (auto& object : m_objects)
	{
		for (auto& behaviour : object->GetBehaviours())
		{
			CameraComponent* camera = dynamic_cast<CameraComponent*>(behaviour.get());
			if (camera == nullptr || !camera->enabled) continue;
			if (best == nullptr || camera->priority > best->priority)
			{
				best = camera;
			}
		}
	}
	return best;
}

void Scene::ApplyActiveCamera(float dt)
{
	Camera* camera = m_playContext.camera;
	CameraComponent* next = FindActiveCamera();
	if (camera == nullptr || next == nullptr)
	{
		m_activeCamera = nullptr;   // 카메라 오브젝트가 없으면 에디터 카메라를 그대로 씀 (cameraDriven 도 false)
		return;
	}
	if (next != m_activeCamera)
	{
		// 카메라 전환. 첫 활성화(재생 시작)는 즉시 전환하고, 그 뒤에는 새 카메라의 blendTime 동안 현재 시점에서 보간함.
		m_blendFrom.position = camera->GetPosition();
		XMStoreFloat4(&m_blendFrom.rotation, XMQuaternionRotationMatrix(camera->GetRotationMatrix()));   // 행렬 → 쿼터니언 (보간용)
		m_blendFrom.fovY = camera->GetFovY();
		m_blendFromOrthoHeight = camera->GetOrthoHeight();
		m_blendDuration = m_activeCamera != nullptr ? (std::max)(0.0f, next->blendTime) : 0.0f;
		m_blendElapsed = 0.0f;
		m_activeCamera = next;
		if (m_blendDuration <= 0.0f)
		{
			m_cameraCut = true;   // 즉시 전환 = 화면이 끊김 → 렌더러가 지난 프레임을 버려야 함
		}
		Log::Info("활성 카메라: %s (priority %d%s)", next->GetOwner().GetName().c_str(), next->priority, m_blendDuration > 0.0f ? ", 블렌드" : "");
	}

	CameraPose pose = next->GetPose();
	float orthoHeight = next->orthoSize;   // 투영 방식은 새 카메라 것을 바로 쓰고 직교 크기만 블렌드함
	if (m_blendDuration > 0.0f && m_blendElapsed < m_blendDuration)
	{
		m_blendElapsed += dt;
		const float x = (std::min)(1.0f, m_blendElapsed / m_blendDuration);
		const float t = x * x * (3.0f - 2.0f * x);   // smoothstep
		pose.position.x = m_blendFrom.position.x + (pose.position.x - m_blendFrom.position.x) * t;
		pose.position.y = m_blendFrom.position.y + (pose.position.y - m_blendFrom.position.y) * t;
		pose.position.z = m_blendFrom.position.z + (pose.position.z - m_blendFrom.position.z) * t;
		// 회전은 쿼터니언 slerp. 이전의 yaw/pitch 별 lerp 는 roll 을 표현할 수 없고,
		// 두 각을 따로 보간하면 수직 근처에서 경로가 휘었음.
		// slerp 는 언제나 두 자세 사이의 최단 호를 따르므로 "yaw 를 짧은 쪽으로 감기" 처리도 필요 없음.
		const XMVECTOR from = XMLoadFloat4(&m_blendFrom.rotation);
		const XMVECTOR to = XMLoadFloat4(&pose.rotation);
		XMStoreFloat4(&pose.rotation, XMQuaternionNormalize(XMQuaternionSlerp(from, to, t)));
		pose.fovY = m_blendFrom.fovY + (pose.fovY - m_blendFrom.fovY) * t;
		orthoHeight = m_blendFromOrthoHeight + (orthoHeight - m_blendFromOrthoHeight) * t;
	}
	camera->SetPosition(pose.position);
	camera->SetRotation(pose.GetRotationMatrix());
	camera->SetLens(pose.fovY, camera->GetAspect(), next->nearZ, next->farZ);
	camera->SetOrthoHeight(orthoHeight);
	camera->SetUsePerspectiveProjection(!next->orthographic);
	m_playContext.cameraDriven = true;
}

void Scene::FixedUpdate(float fixedDt)
{
	if (!m_playing) return;
	for (size_t i = 0; i < m_objects.size(); ++i)
	{
		if (m_objects[i]->IsMarkedForDestroy()) continue;
		auto& behaviours = m_objects[i]->GetBehaviours();
		for (size_t b = 0; b < behaviours.size(); ++b)
		{
			Behaviour& behaviour = *behaviours[b];
			if (behaviour.HasStarted() && behaviour.enabled)
			{
				behaviour.FixedUpdate(fixedDt);   // Start 전에는 호출하지 않음 (Start 는 Update 에서 먼저 호출됨)
			}
		}
	}
	FlushDestroyed();
}

void Scene::EndPlay()
{
	m_playing = false;
	if (m_playContext.ui != nullptr)
	{
		m_playContext.ui->EndPlay(*this);
	}
	m_activeCamera = nullptr;
	if (m_savedLens.valid && m_playContext.camera != nullptr)   // 재생 중 카메라 컴포넌트가 바꾼 렌즈를 재생 전 값으로
	{
		Camera& camera = *m_playContext.camera;
		camera.SetLens(m_savedLens.fovY, camera.GetAspect(), m_savedLens.nearZ, m_savedLens.farZ);
		camera.SetOrthoHeight(m_savedLens.orthoHeight);
		camera.SetUsePerspectiveProjection(m_savedLens.perspective);
		m_savedLens.valid = false;
	}
	for (auto& object : m_objects)
	{
		for (auto& behaviour : object->GetBehaviours())
		{
			behaviour->EndPlay();
		}
	}
}

namespace
{
	// 모델 경로 비교: 구분자(/ \)와 대소문자를 무시함 (AssetManager 의 캐시 키 규칙과 같음).
	bool SameModelPath(const std::wstring& a, const std::wstring& b)
	{
		if (a.size() != b.size()) return false;
		for (size_t i = 0; i < a.size(); ++i)
		{
			wchar_t x = a[i] == L'/' ? L'\\' : a[i];
			wchar_t y = b[i] == L'/' ? L'\\' : b[i];
			if (towlower(x) != towlower(y)) return false;
		}
		return true;
	}
}

const Mesh* Scene::FindModelMesh(const std::wstring& modelPath, uint32_t meshIndex) const
{
	if (modelPath.empty()) return nullptr;
	for (size_t i = 0; i < m_meshSources.size() && i < m_meshes.size(); ++i)
	{
		const MeshSource& source = m_meshSources[i];
		if (source.type == MeshSource::Type::Model && source.meshIndex == meshIndex && SameModelPath(source.modelPath, modelPath)) return m_meshes[i].get();
	}
	return nullptr;
}

Material* Scene::FindModelMaterial(const std::wstring& modelPath, int materialIndex) const
{
	if (modelPath.empty() || materialIndex < 0) return nullptr;
	for (const auto& material : m_materials)
	{
		if (material->modelMaterialIndex == materialIndex && SameModelPath(material->modelPath, modelPath)) return material.get();
	}
	return nullptr;
}

Material* Scene::CloneMaterialUnique(const Material& source)
{
	Material copy = source;
	copy.modelPath.clear();
	copy.modelMaterialIndex = -1;
	copy.name += " (Unique)";
	return AddMaterial(copy);
}

size_t Scene::CountMaterialUsers(const Material* material) const
{
	if (material == nullptr) return 0;
	size_t count = 0;
	for (const auto& object : m_objects)
	{
		bool uses = object->GetMaterial() == material;
		if (!uses)
		{
			for (const Material* slot : object->GetSlotMaterials())
			{
				if (slot == material)
				{
					uses = true;
					break;
				}
			}
		}
		if (uses)
		{
			++count;
		}
	}
	return count;
}

size_t Scene::AddModel(Model&& model, const Transform& transform)
{
	const size_t created = AddModel(static_cast<const Model&>(model), transform);
	model.meshes.clear();
	model.materials.clear();
	model.images.clear();
	model.instances.clear();
	return created;
}

size_t Scene::AddModel(const Model& model, const Transform& transform)
{
	// 같은 모델(sourcePath)의 메시·재질이 이미 씬에 있으면 그것을 공유하고, 없는 것만 넣음.
	// 메시는 모델의 것을 함께 소유하고(정점·인덱스를 복사하지 않음) 재질은 복사함.
	// 인스턴스는 인덱스로 참조하므로 순서만 지키면 됨.
	// sourcePath 가 비어 있으면(AssetManager 를 거치지 않은 모델) 공유할 키가 없으므로 매번 새로 넣음.
	std::vector<const Mesh*> meshes;
	meshes.reserve(model.meshes.size());
	for (size_t i = 0; i < model.meshes.size(); ++i)
	{
		const Mesh* shared = FindModelMesh(model.sourcePath, static_cast<uint32_t>(i));
		if (shared == nullptr)
		{
			shared = AddSharedMesh(model.meshes[i], MeshSource::FromModel(model.sourcePath, static_cast<uint32_t>(i)));
			if (shared == nullptr) continue;   // 빈 자리 (일어나지 않음 — 로더는 만든 메시만 넣음)
		}
		meshes.push_back(shared);
	}
	std::vector<const Material*> materials;
	materials.reserve(model.materials.size());
	for (size_t i = 0; i < model.materials.size(); ++i)
	{
		const Material* shared = FindModelMaterial(model.sourcePath, static_cast<int>(i));
		if (shared == nullptr)
		{
			Material copy = model.materials[i];
			if (!model.sourcePath.empty())
			{
				copy.modelPath = model.sourcePath;
				copy.modelMaterialIndex = static_cast<int>(i);
			}
			shared = AddMaterial(copy);
		}
		materials.push_back(shared);
	}
	AddModelImages(model);   // 이미 있는 이미지는 건너뜀

	// 노드가 여럿이면 빈 루트 오브젝트 하나를 만들어 그 아래에 인스턴스를 자식으로 둠
	// (유니티가 모델 프리팹을 놓을 때와 같음).
	// 루트가 placement(transform)를 갖고 자식은 로컬 = pre(노드 월드 행렬) 이므로
	// 결과 월드 행렬은 이전(pre × placement)과 정확히 같음.
	// 이제 루트 하나를 옮기면 모델 전체가 따라오고, Hierarchy 에서 접힘.
	// 노드가 하나면 루트 없이 그 오브젝트가 placement 를 가짐 (이전과 동일).
	size_t validInstances = 0;
	for (const ModelInstance& instance : model.instances)
	{
		if (instance.meshIndex < meshes.size())
		{
			++validInstances;
		}
	}
	GameObject* root = nullptr;
	if (validInstances > 1)
	{
		std::string rootName = Log::ToUtf8(model.sourcePath.c_str());
		rootName = rootName.substr(rootName.find_last_of("\\/") + 1);
		root = &AddObject(nullptr, nullptr, rootName.c_str());
		root->GetTransform() = transform;
	}

	size_t created = root != nullptr ? 1 : 0;
	for (const ModelInstance& instance : model.instances)
	{
		if (instance.meshIndex >= meshes.size()) continue;
		GameObject& object = AddObject(meshes[instance.meshIndex], materials.empty() ? nullptr : materials.back(), instance.name.c_str());
		std::vector<const Material*> slots = materials;   // 슬롯 번호 = 모델 재질 인덱스
		object.SetSlotMaterials(std::move(slots));
		if (root != nullptr)
		{
			object.SetParent(root, false);   // 로컬 값은 pre 만. keepWorld=false: 아래에서 pre 를 직접 넣음
		}
		else
		{
			object.GetTransform() = transform;
		}
		object.GetTransform().SetPreTransform(XMLoadFloat4x4(&instance.world));
		++created;
	}
	return created;
}

void Scene::Clear()
{
	m_playing = false;
	m_activeCamera = nullptr;
	m_objects.clear();
	RenderRevision::BumpStructure();
	m_objectsById.clear();
	m_destroyPending = false;
	m_prefabResources.clear();   // 프리팹 자원 (메시·재질 포인터)은 m_meshes/m_materials 와 함께 사라짐
	m_nextId = 1;
	m_lights.clear();
	m_images.clear();
	m_materials.clear();
	m_meshes.clear();
	m_meshSources.clear();
	m_meshLods.clear();
	environment = SceneEnvironment{};   // 씬 빌더·씬 파일이 다시 정함. 정하지 않으면 스카이박스·IBL 없음
}

void Scene::AddImage(const std::string& name, std::vector<uint8_t>&& encoded)
{
	m_images[name] = std::make_shared<const std::vector<uint8_t>>(std::move(encoded));
}

void Scene::AddImage(const std::string& name, std::shared_ptr<const std::vector<uint8_t>> encoded)
{
	if (encoded != nullptr)
	{
		m_images[name] = std::move(encoded);
	}
}

const std::vector<uint8_t>* Scene::FindImage(const std::string& name) const
{
	auto found = m_images.find(name);
	return found == m_images.end() ? nullptr : found->second.get();
}
