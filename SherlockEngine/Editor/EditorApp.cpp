#include "pch.h"
#include "Editor/EditorApp.h"
#include "Editor/DebugUI.h"
#include "Graphics/Mesh.h"
#include "Graphics/Model.h"
#include "Graphics/TextureImporter.h"
#include "Core/Paths.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include "Scene/SceneSerializer.h"
#include "Scene/CameraComponent.h"
#include "Scene/Rigidbody.h"
#include "UI/UIComponents.h"
#include "UI/UISystem.h"
#include "UI/UILayout.h"
#include "UI/UIWidgets.h"
#include "Editor/ScriptCreator.h"
#include "Editor/GameBuilder.h"
#include "Editor/ProjectGenerator.h"
#include "Editor/ProjectLauncher.h"
#include "Editor/StatCapture.h"
#include "Editor/StatsPanel.h"
#include "Core/Profiler.h"
#include <filesystem>
#include <imgui.h>
#include <imgui_internal.h>   // 호버 중인 창 이름 (되돌리기 단계의 이름)
#include <cmath>
#include <format>   // C++20: 자동 검증 로그 서식 (11-F)

using namespace DirectX;   // 이 파일 안에서만

namespace
{
	// 모든 내장 씬(데모·헬멧·Sponza·새 씬·새 프로젝트)의 기본 환경 = 엔진 콘텐츠 Assets\Cubemap 의 HDR IBL 세트.
	// "asset:" 이름은 프로젝트 Assets → 엔진 Assets 순으로 찾으므로 어느 프로젝트에서나 보이고, Build Game 이
	// 패키지로 복사함. 세기 0.5: 이 세트의 Diffuse·Specular 는 Env 보다 약 2배 밝게 구워져 있어 하늘과 밝기를
	// 맞춤 (12.14절). HDR 이라 톤매핑을 켬.
	void ApplyDefaultEnvironment(Scene& scene)
	{
		scene.environment.skybox = "asset:Cubemap\\CubemapSampleEnvHDR.dds";
		scene.environment.irradiance = "asset:Cubemap\\CubemapSampleDiffuseHDR.dds";
		scene.environment.specular = "asset:Cubemap\\CubemapSampleSpecularHDR.dds";
		scene.environment.brdfLut = "asset:Cubemap\\CubemapSampleBrdf.dds";
		scene.environment.iblIntensity = 0.5f;
		scene.environment.exposure = 1.0f;
		scene.environment.toneMapping = true;
	}
}

EditorApp::EditorApp()
{
}

EditorApp::~EditorApp()
{
	StatCapture::End();   // 재생 중에 창을 닫으면 StopPlay 를 거치지 않으므로 여기서 씀 (모은 값만 씀 — 엔진에 닿지 않음)
}

bool EditorApp::OnInitialize()
{
	ParseAutomation();
	if (GetCommandLineOption(L"stat-capture") == L"1")
	{
		StatCapture::SetArmed(true);
	}
	if (GetCommandLineOption(L"pipeline-stats") == L"1")
	{
		Profiler::SetPipelineStatsEnabled(true);
	}
	TextureImporter::SetBuildEnabled(true);   // 에디터만 텍스처 변환 캐시를 만듦 (게임 빌드는 있으면 쓰기만 함)

	// 씬은 설정 engine.scene 으로 정함 (실행 인자 --scene= 이 덮어씀). 기본은 데모 씬.
	// 에디터 콜백 (메뉴·단축키 → 앱)
	m_editorCallbacks.saveScene = [this](const std::wstring& path)
	{
		return SaveSceneFile(path);
	};
	// 구조를 바꾸는 콜백은 큐에 넣음 (위젯을 그리는 도중 오브젝트 벡터가 바뀌지 않게). 결과(선택·메시지)는
	// 명령이 실행될 때 정함.
	m_editorCallbacks.switchScene = [this](int mode)
	{
		Enqueue("Switch scene", [this, mode]()
		{
			LoadSceneMode(static_cast<SceneMode>(mode));
		});
	};
	m_editorCallbacks.loadScene = [this](const std::wstring& path)
	{
		Enqueue("Load scene", [this, path]()
		{
			m_editor.SetMessage(LoadSceneFile(path) ? "loaded" : "load failed");
		});
		return true;
	};
	m_editorCallbacks.newScene = [this]()
	{
		Enqueue("New scene", [this]()
		{
			BuildEmptyScene();
			m_editor.SetMessage("new scene");
		});
	};
	m_editorCallbacks.addPrimitive = [this](int type)
	{
		Enqueue("Add object", [this, type]()
		{
			AddPrimitive(type);
			m_editor.SetSelectedObject(static_cast<int>(GetEngine().GetScene().GetObjects().size()) - 1);   // 새 오브젝트는 목록 끝에 붙음
		});
	};
	m_editorCallbacks.addUI = [this](int kind, int parentIndex)
	{
		// 부모는 인덱스가 아니라 ID 로 넘김 (큐 실행 전에 벡터가 바뀔 수 있음)
		const GameObject* parent = GetEngine().GetScene().GetObject(parentIndex < 0 ? SIZE_MAX : static_cast<size_t>(parentIndex));
		const uint64_t parentId = parent != nullptr ? parent->GetId() : 0;
		static const char* const kLabels[] = { "Add Canvas", "Add UI Image", "Add UI Text", "Add UI Button", "Add UI Toggle", "Add UI Slider", "Add UI Scroll View", "Add UI Panel", "Add Event System" };
		Enqueue(kind >= 0 && kind < 9 ? kLabels[kind] : "Add UI", [this, kind, parentId]()
		{
			Scene& scene = GetEngine().GetScene();
			const GameObject* target = parentId != 0 ? scene.FindById(parentId) : nullptr;
			const int created = AddUIElement(kind, target != nullptr ? static_cast<int>(scene.IndexOf(target)) : -1);
			if (created >= 0)
			{
				m_editor.SetSelectedObject(created);
			}
		});
	};
	m_editorCallbacks.deleteObject = [this](int index)
	{
		const GameObject* object = GetEngine().GetScene().GetObject(index < 0 ? SIZE_MAX : static_cast<size_t>(index));
		if (object == nullptr) return;
		const uint64_t id = object->GetId();   // 인덱스가 아니라 ID 로 기억함: 큐에서 실행될 때까지 벡터가 바뀌어도 같은 오브젝트를 지움
		Enqueue("Delete object", [this, id]()
		{
			Scene& scene = GetEngine().GetScene();
			if (const GameObject* target = scene.FindById(id))
			{
				DeleteObject(static_cast<int>(scene.IndexOf(target)));
			}
		});
	};
	m_editorCallbacks.placeModel = [this](const std::wstring& path, const XMFLOAT3& position)
	{
		Enqueue("Place model", [this, path, position]()
		{
			PlaceModel(path, position);
		});
	};
	m_editorCallbacks.undo = [this]()
	{
		Enqueue("Undo", [this]()
		{
			UndoRedo(true);
		}, false);
	};
	m_editorCallbacks.redo = [this]()
	{
		Enqueue("Redo", [this]()
		{
			UndoRedo(false);
		}, false);
	};
	m_editorCallbacks.duplicateObject = [this](int index)
	{
		const GameObject* object = GetEngine().GetScene().GetObject(index < 0 ? SIZE_MAX : static_cast<size_t>(index));
		if (object == nullptr) return;
		const uint64_t id = object->GetId();
		Enqueue("Duplicate", [this, id]()
		{
			DuplicateObject(id);
		});
	};
	m_editorCallbacks.savePrefab = [this](int index)
	{
		const GameObject* object = GetEngine().GetScene().GetObject(index < 0 ? SIZE_MAX : static_cast<size_t>(index));
		if (object == nullptr) return;
		const uint64_t id = object->GetId();
		Enqueue("Save prefab", [this, id]()
		{
			SavePrefabOf(id);
		});
	};
	m_editorCallbacks.command = [this](const std::string& label, std::function<void()> run)
	{
		Enqueue(label, std::move(run));
	};
	m_editorCallbacks.instantiatePrefab = [this](const std::wstring& path, const XMFLOAT3& position)
	{
		Enqueue("Instantiate prefab", [this, path, position]()
		{
			InstantiatePrefabAt(path, position);
		});
	};
	m_editorCallbacks.play = [this]()
	{
		StartPlay();
	};
	m_editorCallbacks.pauseToggle = [this]()
	{
		TogglePause();
	};
	m_editorCallbacks.stop = [this]()
	{
		StopPlay();
	};
	m_editorCallbacks.stepFrame = [this]()
	{
		StepFrame();
	};
	m_editorCallbacks.openProject = [this](const std::wstring& path)
	{
		return OpenProjectAndScene(path);
	};
	m_editorCallbacks.newProject = [this](const std::wstring& parent, const std::string& name, std::string& error)
	{
		return CreateProject(parent, name, error);
	};
	m_editorCallbacks.buildScripts = [this]()
	{
		BuildScripts();
	};
	m_editorCallbacks.saveProject = [this]()
	{
		return GetProject().Save();
	};

	// 프로젝트가 있으면(AppBase 가 --project / exe 상위 폴더 / Projects\SherlockTestScenes 순으로 찾았음)
	// 그 프로젝트의 시작 씬을 로드함. 없으면 engine.scene 을 씀.
	// 스크립트 DLL 은 AppBase::Initialize 가 이미 올렸음.
	// 옛 형식 프로젝트면 솔루션을 스크립트 DLL 형식으로 다시 만듦.
	if (GetProject().IsLoaded())
	{
		ProjectGenerator::EnsureUpToDate(GetProject());
		m_scriptSources = ScriptModule::CountScriptSources(GetProject());
	}
	SyncProjectInfo();
	m_editor.OnProjectChanged();
	if (GetProject().IsLoaded())
	{
		ProjectLauncher::AddRecent(GetProject().GetName(), GetProject().GetFilePath());
		if (!GetProject().startScene.empty())
		{
			std::wstring path = Paths::GetSceneDir() + std::wstring(GetProject().startScene.begin(), GetProject().startScene.end());
			m_editor.scenePath = path;
			if (GetCommandLineOption(L"scene").empty() && LoadSceneFile(path)) return true;   // --scene= 이 있으면 그 값을 우선함 (자동 검증)
		}
	}

	SceneMode mode = SceneMode::Demo;
	const std::string option = GetConfig().GetString("engine.scene", "demo");
	if (option.size() > 5 && _stricmp(option.c_str() + option.size() - 5, ".json") == 0)
	{
		// 저장한 씬 파일을 로드함. 실패하면 데모 씬으로 실행.
		std::wstring path(option.begin(), option.end());
		if (path.find(L':') == std::wstring::npos && path[0] != L'\\')
		{
			path = Paths::GetSceneDir() + path;   // 상대 경로는 씬 폴더 기준
		}
		m_editor.scenePath = path;
		if (LoadSceneFile(path)) return true;
	}
	if (_stricmp(option.c_str(), "helmet") == 0)
	{
		mode = SceneMode::Helmet;
	}
	else if (_stricmp(option.c_str(), "sponza") == 0)
	{
		mode = SceneMode::Sponza;
	}
	else if (_stricmp(option.c_str(), "demo") != 0)
	{
		Log::Warn("알 수 없는 engine.scene 값 '%s'. 데모 씬으로 실행.", option.c_str());
	}

	LoadSceneMode(mode);
	return true;
}

const char* EditorApp::GetSceneName() const
{
	switch (m_sceneMode)
	{
	case SceneMode::Helmet: return "DamagedHelmet";
	case SceneMode::Sponza: return "Sponza";
	case SceneMode::File:   return "File";
	default:                return "Demo";
	}
}

void EditorApp::LoadSceneMode(SceneMode mode)
{
	if (mode >= SceneMode::Count)
	{
		mode = SceneMode::Demo;
	}
	m_editor.ClearSelection();
	Scene& scene = GetEngine().GetScene();
	// Renderer 캐시는 메시·재질 포인터를 키로 씀. 그래서 씬을 비우기 전에 캐시를 먼저 버림 — 새로 만든 메시가
	// 우연히 같은 주소를 받으면 옛 GPU 버퍼가 그대로 쓰일 수 있기 때문임.
	GetEngine().GetRenderer().InvalidateScene(GetEngine().GetScene(), true);
	GetEngine().GetScene().Clear();
	m_modelStats = ModelStats{};
	m_sceneMode = mode;

	// 그림자 값은 씬의 환경(environment.shadow)에 있어서 Clear() 가 기본값으로 되돌림. 모델 씬은 아래에서
	// 모델 크기에 맞게 정함.
	bool ok = true;
	if (mode == SceneMode::Demo)
	{
		BuildDemoScene();
	}
	else
	{
		ok = BuildModelScene(mode);
	}

	if (!ok)
	{
		Log::Error("씬 '%s' 를 만들지 못해 데모 씬으로 돌아간다.", GetSceneName());
		GetEngine().GetRenderer().InvalidateScene(GetEngine().GetScene(), true);
		GetEngine().GetScene().Clear();
		m_sceneMode = SceneMode::Demo;
		BuildDemoScene();
	}
	Log::Info("씬 전환: %s (오브젝트 %zu, 메시 %zu, 재질 %zu, 이미지 %zu)", GetSceneName(), scene.GetObjects().size(), scene.GetMeshes().size(), scene.GetMaterials().size(), scene.GetImageCount());
	ResetHistory();   // 새 씬이므로 이전 씬의 되돌리기 이력은 의미가 없음
}

void EditorApp::BuildDemoScene()
{
	Scene& scene = GetEngine().GetScene();
	Camera& camera = GetEngine().GetCamera();
	// 바닥 평면 위에서 여러 개의 구·큐브가 서로 다른 변환으로 놓임 (재생 중에는 그중 일부만 움직임).
	// 같은 구 메시를 서로 다른 Material로 여러 개 그림.
	// 정점 색은 전부 흰색으로 두고 색은 Material이 정함.
	const XMFLOAT4 white(1.0f, 1.0f, 1.0f, 1.0f);
	// 출처(MeshSource)를 함께 넣어 씬을 JSON 으로 저장·복원할 수 있게 함.
	Mesh* floor = scene.AddMesh(Mesh::CreatePlane(40.0f, 40.0f, 21, 21, white), MeshSource::Plane(40.0f, 40.0f, 21, 21, white));
	Mesh* sphere = scene.AddMesh(Mesh::CreateSphere(2.5f, 32, 16, white), MeshSource::Sphere(2.5f, 32, 16, white));
	Mesh* cube = scene.AddMesh(Mesh::CreateCube(3.0f, white), MeshSource::Cube(3.0f, white));
	Mesh* cylinder = scene.AddMesh(Mesh::CreateCylinder(1.5f, 1.0f, 4.0f, 24, 4, white), MeshSource::Cylinder(1.5f, 1.0f, 4.0f, 24, 4, white));

	// 텍스처. 바닥은 절차적 체커를 8×8 로 타일링하고 비등방 샘플러를 씀(비스듬히 보는 면의 밉맵 검증).
	// 바닥에도 약한 노멀 맵을 적용함.
	Material floorMat;
	floorMat.name = "Floor";
	floorMat.baseColor = XMFLOAT4(0.9f, 0.9f, 0.95f, 1.0f);
	floorMat.roughness = 0.75f;   // PBR (예전 Blinn-Phong: 스페큘러 0.2, 광택 8)
	floorMat.albedoTexture = "builtin:checker";
	floorMat.uvScale = XMFLOAT2(8.0f, 8.0f);
	floorMat.sampler = SamplerPreset::AnisotropicWrap;
	floorMat.normalTexture = "bumps_normal.png";
	floorMat.normalStrength = 0.6f;

	// UV 검증용 파일 텍스처 (Assets/Textures/uv_checker.png, sRGB). 빨강=(0,0) 초록=u+ 파랑=v+.
	Material uvChecker;
	uvChecker.name = "UVChecker";
	uvChecker.albedoTexture = "uv_checker.png";
	uvChecker.roughness = 0.45f;

	Material blueMatte;
	blueMatte.name = "BlueMatte";
	blueMatte.baseColor = XMFLOAT4(0.2f, 0.35f, 0.9f, 1.0f);
	blueMatte.roughness = 0.85f;
	blueMatte.albedoTexture = "builtin:checker";
	blueMatte.uvScale = XMFLOAT2(2.0f, 1.0f);

	Material goldWire;
	goldWire.name = "GoldWire";
	goldWire.baseColor = XMFLOAT4(1.0f, 0.8f, 0.2f, 1.0f);
	goldWire.wireframe = true;

	// 노멀 맵. 알베도 없이 색만 있는 재질에서 요철이 가장 잘 보임.
	Material orange;
	orange.name = "Orange";
	orange.baseColor = XMFLOAT4(0.9f, 0.5f, 0.3f, 1.0f);
	orange.roughness = 0.4f;
	orange.normalTexture = "bumps_normal.png";
	orange.normalStrength = 1.5f;

	Material green;
	green.name = "Green";
	green.baseColor = XMFLOAT4(0.4f, 0.8f, 0.5f, 1.0f);
	green.metallic = 1.0f;   // 데모 씬의 금속 하나 — 하늘(환경)이 비쳐 보임
	green.roughness = 0.3f;
	green.normalTexture = "bumps_normal.png";
	green.uvScale = XMFLOAT2(4.0f, 2.0f);

	// 감마 검증: sRGB 128 회색을 조명 없이 출력함. 화면 픽셀 값이 128이어야 함.
	Material grayCard;
	grayCard.name = "GrayCard128";
	grayCard.albedoTexture = "builtin:gray128";
	grayCard.unlit = true;

	const Material* floorMaterial = scene.AddMaterial(floorMat);
	const Material* uvMaterial = scene.AddMaterial(uvChecker);
	const Material* blueMaterial = scene.AddMaterial(blueMatte);
	const Material* goldMaterial = scene.AddMaterial(goldWire);
	const Material* orangeMaterial = scene.AddMaterial(orange);
	const Material* greenMaterial = scene.AddMaterial(green);
	const Material* grayMaterial = scene.AddMaterial(grayCard);

	scene.AddObject(floor, floorMaterial, "Floor");

	// 같은 구 메시에 서로 다른 재질 세 개. 움직임은 프로젝트 Scripts 의 스크립트가 맡고 ▶ Play 중에만 동작함.
	// 예전의 Orbit·Bob·Pulse 같은 기성 컴포넌트는 없음 —
	// 그런 움직임은 스크립트의 Update 에서 Transform 함수를 호출해 직접 구현함 (Rotator.cpp 참고).
	GameObject& center = scene.AddObject(sphere, uvMaterial, "SphereCenter");
	center.GetTransform().SetPosition(0.0f, 2.5f, 0.0f);
	if (auto* body = dynamic_cast<Rigidbody*>(center.AddBehaviour("Rigidbody")))
	{
		body->radius = 2.5f;   // 점프용
	}
	center.AddBehaviour("PlayerController");   // 방향키 이동 + Space 점프 (Projects/Sample/Scripts/PlayerController.cpp)
	scene.AddObject(sphere, blueMaterial, "SphereOrbit").GetTransform().SetPosition(8.0f, 2.5f, 0.0f);
	scene.AddObject(sphere, goldMaterial, "SpherePulse").GetTransform().SetPosition(-10.0f, 2.5f, 8.0f);

	GameObject& cubeStatic = scene.AddObject(cube, uvMaterial, "CubeStatic");
	cubeStatic.GetTransform().SetPosition(10.0f, 1.5f, 10.0f);
	if (auto* body = dynamic_cast<Rigidbody*>(cubeStatic.AddBehaviour("Rigidbody")))
	{
		body->initialVelocity = XMFLOAT3(0.0f, 9.0f, 0.0f);   // 위로 튀어 올랐다가 떨어져 다시 튐
	}
	scene.AddObject(cube, orangeMaterial, "CubeBob").GetTransform().SetPosition(-8.0f, 3.0f, -8.0f);

	GameObject& cylinder0 = scene.AddObject(cylinder, greenMaterial, "Cylinder");
	cylinder0.GetTransform().SetPosition(8.0f, 2.0f, -10.0f);
	cylinder0.GetTransform().SetRotation(0.3f, 0.0f, 0.0f);   // 살짝 기울임
	cylinder0.AddBehaviour("Rotator");                        // 예제 스크립트: 초당 60° 자전 (Projects/Sample/Scripts/Rotator.cpp)

	// 회색 카드: 카메라 가까이에 정면을 향하도록 놓음.
	scene.AddObject(cube, grayMaterial, "GrayCard").GetTransform().SetPosition(14.0f, 1.5f, -14.0f);

	// 조명. 0번 방향광이 그림자를 만듦. 점광·스포트라이트도 두어 여러 종류의 조명을 편집해 볼 수 있게 함.
	scene.GetLights().push_back(Light{});

	Light pointLight;
	pointLight.type = LightType::Point;
	pointLight.position = XMFLOAT3(-6.0f, 5.0f, -4.0f);
	pointLight.color = XMFLOAT3(1.0f, 0.55f, 0.35f);
	pointLight.intensity = 3.0f;
	pointLight.range = 18.0f;
	scene.GetLights().push_back(pointLight);

	Light spotLight;
	spotLight.type = LightType::Spot;
	spotLight.position = XMFLOAT3(10.0f, 10.0f, 2.0f);
	spotLight.direction = XMFLOAT3(0.0f, -1.0f, 0.0f);
	spotLight.color = XMFLOAT3(0.4f, 0.6f, 1.0f);
	spotLight.intensity = 4.0f;
	spotLight.range = 25.0f;
	scene.GetLights().push_back(spotLight);

	scene.ambientColor = XMFLOAT3(0.12f, 0.12f, 0.12f);
	scene.clearColor[0] = 0.1f;
	scene.clearColor[1] = 0.1f;
	scene.clearColor[2] = 0.3f;
	scene.clearColor[3] = 1.0f;
	ApplyDefaultEnvironment(scene);   // HDR 스카이박스 + IBL (ambientColor 는 IBL 이 있으면 쓰이지 않음)

	// 첫 시점: 씬 전체가 보이도록 조금 뒤에서 바라봄.
	camera.SetLookAt(XMFLOAT3(18.0f, 16.0f, -28.0f), XMFLOAT3(0.0f, 2.0f, 0.0f));

	// 씬 안의 메인 카메라. 에디터에서 옮길 수 있고,
	// 재생 중에는 이 카메라가 놓인 자리에서 보간 없이 그대로 봄.
	// 추적 카메라를 원하면 Inspector 에서 FollowTarget(target = SphereCenter) 을 붙이면 됨.
	AddCameraObject("Main Camera");
}

bool EditorApp::BuildModelScene(SceneMode mode)
{
	Scene& scene = GetEngine().GetScene();
	Camera& camera = GetEngine().GetCamera();
	// glTF 모델이 텍스처·노멀맵·그림자와 함께 두 백엔드에서 똑같이 표시됨.
	const wchar_t* relative = mode == SceneMode::Helmet ? L"Models\\DamagedHelmet\\DamagedHelmet.glb" : L"Models\\Sponza\\Sponza.gltf";
	// AssetManager 캐시. 두 번째 전환부터는 파싱하지 않음 (패널의 hits 로 확인).
	const Model* cached = GetEngine().GetAssets().GetModel(relative);
	if (cached == nullptr) return false;
	const Model& model = *cached;
	const Bounds bounds = model.bounds;
	m_modelStats = model.stats;

	const XMFLOAT4 white(1.0f, 1.0f, 1.0f, 1.0f);

	if (mode == SceneMode::Helmet)
	{
		// 헬멧(지름 ≈ 2)을 바닥 위에 올려 그림자가 보이게 함. 바닥은 체커 + 약한 노멀 맵.
		Transform placement;
		placement.SetPosition(0.0f, -bounds.min.y + 0.05f, 0.0f);
		scene.AddModel(model, placement);

		Mesh* floor = scene.AddMesh(Mesh::CreatePlane(12.0f, 12.0f, 7, 7, white), MeshSource::Plane(12.0f, 12.0f, 7, 7, white));
		Material floorMat;
		floorMat.name = "Floor";
		floorMat.baseColor = XMFLOAT4(0.85f, 0.85f, 0.9f, 1.0f);
		floorMat.roughness = 0.75f;
		floorMat.albedoTexture = "builtin:checker";
		floorMat.uvScale = XMFLOAT2(3.0f, 3.0f);
		floorMat.sampler = SamplerPreset::AnisotropicWrap;
		scene.AddObject(floor, scene.AddMaterial(floorMat), "Floor");

		Light sun;
		sun.direction = XMFLOAT3(0.45f, -0.8f, 0.4f);
		sun.intensity = 1.6f;
		scene.GetLights().push_back(sun);
		Light fill;
		fill.type = LightType::Point;
		fill.position = XMFLOAT3(-3.0f, 2.5f, -2.0f);
		fill.color = XMFLOAT3(1.0f, 0.7f, 0.5f);
		fill.intensity = 1.5f;
		fill.range = 12.0f;
		fill.castShadows = false;   // 지역광 그림자는 타일을 쓰므로 기본은 꺼 둠
		scene.GetLights().push_back(fill);
		scene.ambientColor = XMFLOAT3(0.18f, 0.18f, 0.2f);
		scene.clearColor[0] = 0.12f;
		scene.clearColor[1] = 0.13f;
		scene.clearColor[2] = 0.18f;
		scene.clearColor[3] = 1.0f;
		ApplyDefaultEnvironment(scene);   // 헬멧도 HDR 환경 (그 전에는 어두운 배경)

		scene.environment.shadow.orthoSize = 10.0f;
		scene.environment.shadow.distance = 12.0f;
		scene.environment.shadow.bias = 0.0008f;

		const float top = bounds.max.y - bounds.min.y + 0.05f;
		camera.SetLookAt(XMFLOAT3(2.6f, top * 0.9f, -3.2f), XMFLOAT3(0.0f, top * 0.5f, 0.0f));
		m_moveSpeed = 3.0f;
		AddCameraObject("Main Camera");
	}
	else
	{
		// Sponza: 건물 안에서 바라봄. 태양광은 가파른 각도로 안뜰에 들어옴.
		scene.AddModel(model, Transform{});

		Light sun;
		sun.direction = XMFLOAT3(0.25f, -1.0f, 0.12f);
		sun.intensity = 2.2f;
		scene.GetLights().push_back(sun);
		scene.ambientColor = XMFLOAT3(0.32f, 0.33f, 0.36f);
		scene.clearColor[0] = 0.35f;
		scene.clearColor[1] = 0.45f;
		scene.clearColor[2] = 0.6f;
		scene.clearColor[3] = 1.0f;
		ApplyDefaultEnvironment(scene);   // 안뜰 위로 HDR 하늘이 보임

		const XMFLOAT3 center = bounds.Center();
		const XMFLOAT3 extent = bounds.Extent();
		const float largest = (std::max)((std::max)(extent.x, extent.y), extent.z);
		scene.environment.shadow.orthoSize = largest * 2.2f;
		scene.environment.shadow.distance = largest * 2.0f;
		scene.environment.shadow.bias = 0.0006f;

		// 긴 축(x)의 한쪽 끝 안쪽, 사람 눈높이보다 조금 위에서 반대편을 바라봄.
		// 안뜰을 대각선으로 바라봄: 위치는 긴 축(x)의 한쪽 끝, 짧은 축(z)의 한쪽 옆, 눈높이 ≈ 바닥 + 2.6.
		const XMFLOAT3 eye(center.x + extent.x * 0.45f, bounds.min.y + 2.6f, center.z + extent.z * 0.12f);
		const XMFLOAT3 target(center.x - extent.x * 0.9f, bounds.min.y + 4.0f, center.z - extent.z * 0.25f);
		camera.SetLookAt(eye, target);
		m_moveSpeed = (std::max)(2.0f, largest * 0.25f);
		AddCameraObject("Main Camera");
	}
	return true;
}

void EditorApp::OnGUI()
{
	// 에디터가 모든 창을 그림 (도킹 공간·메뉴·씬 뷰·계층·인스펙터·설정·통계·콘솔).
	m_editor.cameraMoveSpeed = m_moveSpeed;
	SyncProjectInfo();
	m_editor.playState = static_cast<Editor::PlayState>(m_playState);   // 표시용 상태. 시간 배율은 슬라이더에서 바뀐 값을 다시 받아옴
	m_editor.timeScale = m_timeScale;
	m_editor.history.canUndo = m_history.CanUndo();
	m_editor.history.canRedo = m_history.CanRedo();
	m_editor.history.undoLabel = m_history.GetUndoLabel();
	m_editor.history.redoLabel = m_history.GetRedoLabel();
	m_editor.history.steps = m_history.GetStepCount();
	m_editor.history.bytes = m_history.GetBytes();
	m_editor.Draw(GetEngine(), GetSceneName(), m_modelStats, m_editorCallbacks);
	m_moveSpeed = m_editor.cameraMoveSpeed;
	m_timeScale = m_editor.timeScale;
	FlushCommands();   // 위젯 순회가 끝난 지금 구조 변경 명령을 실행함. 렌더는 이 뒤라 같은 프레임에 보임
	TrackHistory();
}

// ------------------------------------------------------------------ 명령 큐와 되돌리기

void EditorApp::Enqueue(const std::string& label, std::function<void()> run, bool record)
{
	m_commands.push_back({ label, std::move(run), record });
}

void EditorApp::RunCommand(const std::string& label, const std::function<void()>& run)
{
	Scene& scene = GetEngine().GetScene();
	const bool track = m_playState == PlayState::Editing;   // 재생 중의 편집은 Stop 이 버리므로 기록하지 않음
	// 진행 중이던 위젯 편집이 아직 기록 전이면 먼저 한 단계로 끊음 —
	// 그래야 이 명령의 단계에 섞이지 않고 각각 되돌려짐
	if (track)
	{
		m_history.Commit(scene, "Edit");
	}
	run();
	if (track && m_history.Commit(scene, label))
	{
		Log::Info("되돌리기 이력: '%s' (단계 %zu, %.1f KB)", label.c_str(), m_history.GetStepCount(), m_history.GetBytes() / 1024.0);
	}
}

void EditorApp::FlushCommands()
{
	if (m_commands.empty()) return;
	// 명령이 새 명령을 큐에 넣을 수 있으므로 지금 쌓인 것만 떼어 내 실행함 (새로 들어온 것은 다음 프레임)
	std::vector<PendingCommand> batch;
	batch.swap(m_commands);
	for (PendingCommand& command : batch)
	{
		if (command.record)
		{
			RunCommand(command.label, command.run);
		}
		else
		{
			command.run();
		}
	}
}

void EditorApp::TrackHistory()
{
	if (m_playState != PlayState::Editing) return;
	// "입력이 진행 중" = 위젯이 활성이거나(슬라이더 드래그·글자 입력)
	// 마우스 버튼이 눌려 있거나(클릭·계층 끌기·카메라 룩) 기즈모를 잡고 있음.
	// 진행 중 → 끝난 프레임에 EditorHistory 가 씬을 한 번 직렬화해 이전 기준과 비교함. 끌기 한 번 = 한 단계.
	const bool busy = ImGui::IsAnyItemActive() || ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || m_editor.IsGizmoUsing() || m_forceBusy;
	std::string label = "Edit";
	if (busy)
	{
		// 단계 이름 = 마우스가 올라 있는 창 (Inspector·Materials·Lights·Hierarchy·Scene …). 팝업(##…)이면 그냥 Edit
		const ImGuiContext& g = *ImGui::GetCurrentContext();
		if (g.HoveredWindow != nullptr && g.HoveredWindow->RootWindow != nullptr)
		{
			const char* name = g.HoveredWindow->RootWindow->Name;
			if (name != nullptr && name[0] != '#' && name[0] != '\0')
			{
				label = std::string("Edit ") + name;
			}
		}
	}
	m_history.UpdateGesture(GetEngine().GetScene(), busy, label);
}

void EditorApp::ResetHistory()
{
	m_history.Reset(GetEngine().GetScene());
	ReleaseCullFreeze("씬 교체");   // 씬을 통째로 갈아 끼울 때마다 불리므로 여기서 같이 풂
}

void EditorApp::ReleaseCullFreeze(const char* reason)
{
	Renderer& renderer = GetEngine().GetRenderer();
	if (!renderer.IsCullFrozen()) return;
	renderer.SetCullFreeze(false, GetEngine().GetCamera(), renderer.GetCullFreezeParts());   // 항목 선택은 남김
	Log::Info("컬링 고정 해제: %s", reason);
}

void EditorApp::UndoRedo(bool undo)
{
	if (m_playState != PlayState::Editing) return;   // 재생 중에는 Stop 으로 되돌림
	Scene& scene = GetEngine().GetScene();
	m_history.Commit(scene, "Edit");   // 아직 기록 전인 편집이 있으면 먼저 기록해야 그것까지 되돌릴 수 있음
	const std::string label = undo ? m_history.GetUndoLabel() : m_history.GetRedoLabel();
	const uint64_t selectedId = m_editor.GetSelectedId();
	const bool ok = undo ? m_history.Undo(scene) : m_history.Redo(scene);
	if (!ok)
	{
		m_editor.SetMessage(undo ? "nothing to undo" : "nothing to redo");
		return;
	}
	// 되돌리면 오브젝트가 모두 새로 만들어져 포인터가 바뀜 → 선택은 ID 로 다시 잡음 (그 오브젝트가 없어졌으면
	// 선택 해제)
	const GameObject* selected = scene.FindById(selectedId);
	m_editor.SetSelectedObject(selected != nullptr ? static_cast<int>(scene.IndexOf(selected)) : -1);
	// 되돌리기는 오브젝트를 한 번에 옛 자세로 옮김 —
	// 움직임이 아니라 편집이므로 속도·TAA 의 지난 프레임을 버림 (한 프레임 번짐·잔상 방지)
	GetEngine().GetRenderer().ResetTemporalHistory();
	m_editor.SetMessage((undo ? "undo: " : "redo: ") + label);
	Log::Info("%s: '%s' (이력 위치 %zu/%zu)", undo ? "되돌리기" : "다시 실행", label.c_str(), m_history.GetCurrentIndex(), m_history.GetStepCount());
}

void EditorApp::DuplicateObject(uint64_t id)
{
	Scene& scene = GetEngine().GetScene();
	GameObject* source = scene.FindById(id);
	if (source == nullptr) return;
	GameObject* copy = scene.Instantiate(*source);
	if (copy == nullptr) return;
	// 같은 부모 아래 같은 로컬 자세로 놓음 (월드 자세도 같음). 이름 뒤의 " (Clone)" 은 Scene::Instantiate 가 붙임
	if (source->GetParent() != nullptr)
	{
		copy->SetParent(source->GetParent(), false);
	}
	m_editor.SetSelectedObject(static_cast<int>(scene.IndexOf(copy)));
	m_editor.SetMessage("duplicated " + source->GetName());
	Log::Info("복제: '%s' → '%s' (id %llu → %llu)", source->GetName().c_str(), copy->GetName().c_str(), static_cast<unsigned long long>(source->GetId()), static_cast<unsigned long long>(copy->GetId()));
}

void EditorApp::SavePrefabOf(uint64_t id)
{
	Scene& scene = GetEngine().GetScene();
	GameObject* object = scene.FindById(id);
	if (object == nullptr) return;
	// 파일 이름 = 오브젝트 이름 (경로에 쓸 수 없는 글자는 _ 로). 같은 이름이 있으면 덮어씀 —
	// 이미 놓인 인스턴스는 그대로고, 다음 Instantiate 부터 새 버전을 씀.
	std::string name = object->GetName().empty() ? std::string("Prefab") : object->GetName();
	for (char& c : name)
	{
		if (strchr("\\/:*?\"<>|", c) != nullptr)
		{
			c = '_';
		}
	}
	const std::wstring relative = L"Prefabs\\" + std::wstring(name.begin(), name.end()) + L".prefab";
	if (!SceneSerializer::SavePrefab(scene, *object, Paths::GetAssetRoot() + relative))
	{
		m_editor.SetMessage("save prefab failed");
		return;
	}
	object->SetPrefabSource(Log::ToUtf8(relative.c_str()));   // 이 오브젝트가 곧 그 프리팹의 인스턴스가 됨 (유니티가 Create Prefab 뒤에 하는 것과 같음)
	m_editor.GetContentBrowser().Refresh();
	m_editor.SetMessage("saved prefab " + name);
}

void EditorApp::InstantiatePrefabAt(const std::wstring& relativePath, const XMFLOAT3& position)
{
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	GameObject* root = SceneSerializer::InstantiatePrefab(scene, engine.GetAssets(), Log::ToUtf8(relativePath.c_str()), &position, nullptr);
	if (root == nullptr)
	{
		m_editor.SetMessage("instantiate failed: " + Log::ToUtf8(relativePath.c_str()));
		return;
	}
	m_editor.SetSelectedObject(static_cast<int>(scene.IndexOf(root)));
	m_editor.SetMessage("instantiated " + root->GetName());
	Log::Info("프리팹 배치: %s at (%.2f, %.2f, %.2f)", Log::ToUtf8(relativePath.c_str()).c_str(), position.x, position.y, position.z);
}

void EditorApp::OnFixedUpdate(float fixedDt)
{
	// 고정 스텝 검증용 카운터. 재생 중이면 컴포넌트의 FixedUpdate 를 호출함 (Rigidbody 등).
	++m_fixedUpdates;
	m_fixedTime += fixedDt;
	if (m_playState == PlayState::Playing)
	{
		GetEngine().GetScene().FixedUpdate(fixedDt * m_timeScale);
	}
}

void EditorApp::OnUpdate(float dt)
{
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	Renderer& renderer = engine.GetRenderer();
	Input& input = engine.GetInput();
	const float totalTime = engine.GetTime().GetTotalTime();

	UpdateStatCapture();   // 맨 앞: Profiler·dt·렌더 통계가 모두 직전 프레임 값인 시점
	if (m_auto.active)
	{
		RunAutomation();
	}
	PollScripts(dt);   // 스크립트 DLL 이 새로 빌드됐으면 다시 올림
	UpdateCamera(dt);

	// 렌더 설정 단축키. ImGui 텍스트 입력 중에는 무시함.
	// 화면 전체가 ImGui(도킹)라 WantCaptureKeyboard 는 늘 참임. 그래서 텍스트 입력 중일 때만 막음.
	if (!ImGui::GetIO().WantTextInput)
	{
		if (input.IsKeyPressed(VK_F1))
		{
			renderer.GetSettings().wireframe = !renderer.GetSettings().wireframe;
		}
		if (input.IsKeyPressed(VK_F2))
		{
			renderer.GetSettings().cullBack = !renderer.GetSettings().cullBack;
		}
		if (input.IsKeyPressed(VK_F3))
		{
			engine.GetDevice().SetVSync(!engine.GetDevice().IsVSync());
		}
		if (input.IsKeyPressed(VK_F4))
		{
			renderer.ReloadShaders();
		}
		if (input.IsKeyPressed(VK_F5))
		{
			renderer.GetSettings().srgbOutput = !renderer.GetSettings().srgbOutput;
		}
		// F6: 샘플러 덮어쓰기 순환 (-1 재질 설정 → 0..4 프리셋). 밉맵 유무 비교용.
		if (input.IsKeyPressed(VK_F6))
		{
			renderer.GetSettings().samplerOverride = (renderer.GetSettings().samplerOverride + 2) % 6 - 1;
		}
		if (input.IsKeyPressed(VK_F7))
		{
			m_lightOrbit = !m_lightOrbit;
		}
		if (input.IsKeyPressed(VK_F8))
		{
			renderer.GetSettings().shadows = !renderer.GetSettings().shadows;
		}
		if (input.IsKeyPressed(VK_F9))
		{
			renderer.GetSettings().normalMapping = !renderer.GetSettings().normalMapping;
		}
		// B: 본 디버그 표시 순환 (끔 → 본 + 관절 → 본 + 관절 + 축). 카메라 이동 키(WASD/QE)와 겹치지 않음.
		if (input.IsKeyPressed('B'))
		{
			renderer.GetSettings().debugBones = (renderer.GetSettings().debugBones + 1) % 3;
		}
		// F10 은 재생 일시정지 (편집 중에는 아무것도 움직이지 않으므로).
		if (input.IsKeyPressed(VK_F10))
		{
			TogglePause();
		}
		// 씬 순환
		if (input.IsKeyPressed(VK_F11))
		{
			LoadSceneMode(static_cast<SceneMode>((static_cast<uint8_t>(m_sceneMode) + 1) % static_cast<uint8_t>(SceneMode::Count)));
		}
		// 로그 콘솔 창
		if (input.IsKeyPressed(VK_F12))
		{
			m_editor.showConsole = !m_editor.showConsole;
		}
	}

	// 방향광 0 을 Y축 둘레로 회전시킴 (F7). 그림자가 따라 움직이는지 확인하는 용도임.
	if (m_lightOrbit && !scene.GetLights().empty())
	{
		m_lightAngle += 0.6f * dt;
		scene.GetLights()[0].direction = XMFLOAT3(0.85f * cosf(m_lightAngle), -0.5f, 0.85f * sinf(m_lightAngle));
	}

	// ---- 재생. 컴포넌트의 Update 는 재생 중에만, 시간 배율을 곱한 dt 로 호출함. Step 은 고정 스텝 한 번만 진행함. ----
	(void)totalTime;
	if (m_playState == PlayState::Playing)
	{
		// --frame-dt= 가 있으면 재생 dt 도 그 값 (자동 검증이 실행 속도와 무관하게 — ScrollRect 탄성·키 반복 등)
		const float frameDt = engine.GetRenderer().GetSettings().frameDeltaOverride;
		scene.Update((frameDt > 0.0f ? frameDt : dt) * m_timeScale);
	}
	else if (m_stepOnce)
	{
		m_stepOnce = false;
		const float step = engine.GetTime().GetFixedStep();
		scene.FixedUpdate(step);
		scene.Update(step);
	}
}

// ------------------------------------------------------------------ 프로젝트

void EditorApp::SyncProjectInfo()
{
	Editor::ProjectInfo& info = m_editor.project;
	const Project& project = GetProject();
	info.loaded = project.IsLoaded();
	info.name = project.GetName();
	info.startScene = project.startScene;
	info.root = project.GetRoot();
	info.solutionPath = project.GetSolutionPath();
	info.hasSolution = info.loaded && GetFileAttributesW(info.solutionPath.c_str()) != INVALID_FILE_ATTRIBUTES;
	// 스크립트 DLL 상태
	const ScriptModule& scripts = GetScripts();
	info.scriptSources = m_scriptSources;
	info.scriptsLoaded = scripts.IsLoaded();
	info.scriptTypes = scripts.GetTypeNames().size();
	info.scriptReloads = scripts.GetReloadCount();
	info.scriptsPendingReload = m_playState != PlayState::Editing && scripts.HasNewerBuild();
	info.scriptsError = scripts.GetLastError();
	info.scriptsDll = info.loaded ? ScriptModule::GetDllPath(GetProject()) : std::wstring();
	m_editor.projectStartScene = info.loaded ? &GetProject().startScene : nullptr;

	static std::string lastTitle;
	const std::string title = info.loaded ? "SherlockEditor - " + info.name : "SherlockEditor";
	if (title != lastTitle)
	{
		lastTitle = title;
		SetWindowTextW(GetWindow(), std::wstring(title.begin(), title.end()).c_str());
	}
}

bool EditorApp::OpenProjectAndScene(const std::wstring& pathOrDir)
{
	if (m_playState != PlayState::Editing)
	{
		StopPlay();
	}
	// 이전 프로젝트의 스크립트 DLL 을 내리고(씬을 먼저 비움) 새 프로젝트의 DLL 을 올린 뒤 씬을 읽음.
	{
		Project probe;
		if (!probe.Load(pathOrDir)) return false;
	}
	UnloadProjectScripts();
	if (!OpenProject(pathOrDir)) return false;
	ProjectGenerator::EnsureUpToDate(GetProject());   // 옛 형식(<이름>Editor.vcxproj) 프로젝트를 스크립트 DLL 형식으로 바꿈
	LoadProjectScripts(true);
	m_scriptSources = ScriptModule::CountScriptSources(GetProject());
	SyncProjectInfo();
	m_editor.OnProjectChanged();
	ProjectLauncher::AddRecent(GetProject().GetName(), GetProject().GetFilePath());
	const std::string& start = GetProject().startScene;
	if (!start.empty())
	{
		const std::wstring path = Paths::GetSceneDir() + std::wstring(start.begin(), start.end());
		m_editor.scenePath = path;
		if (LoadSceneFile(path)) return true;
	}
	BuildEmptyScene();
	return true;
}

bool EditorApp::CreateProject(const std::wstring& parentDir, const std::string& name, std::string& error)
{
	Project project;
	if (!Project::Create(parentDir, name, Paths::GetEngineRoot(), project, error)) return false;
	// 프로젝트를 연 뒤 내용을 채움: 예제 스크립트(ScriptCreator 가 프로젝트 Scripts\ 에 씀), 기본 씬, 솔루션
	UnloadProjectScripts();   // 이전 프로젝트의 스크립트 DLL (새 프로젝트는 아직 빌드 전이라 올릴 DLL 이 없음)
	if (!OpenProject(project.GetFilePath()))
	{
		error = "cannot open the new project";
		return false;
	}
	SyncProjectInfo();
	m_editor.OnProjectChanged();
	std::string scriptError;
	if (!ScriptCreator::Create("Rotator", scriptError))
	{
		Log::Warn("새 프로젝트: 예제 스크립트 생성 실패: %s", scriptError.c_str());
	}
	if (!ProjectGenerator::Generate(GetProject(), error))
	{
		Log::Warn("새 프로젝트: 솔루션 생성 실패: %s", error.c_str());   // 솔루션 없이도 프로젝트는 쓸 수 있음
	}
	error.clear();
	BuildEmptyScene();
	const std::wstring scenePath = Paths::GetSceneDir() + L"Main.json";
	SaveSceneFile(scenePath);
	m_editor.scenePath = scenePath;
	ProjectLauncher::AddRecent(GetProject().GetName(), GetProject().GetFilePath());
	m_scriptSources = ScriptModule::CountScriptSources(GetProject());
	Log::Info("새 프로젝트 준비 완료: %s — 스크립트는 Build scripts(또는 Visual Studio 로 %s 의 %sScripts 빌드) 뒤 에디터가 자동으로 올림", name.c_str(), Log::ToUtf8(GetProject().GetSolutionPath().c_str()).c_str(), name.c_str());
	return true;
}

void EditorApp::BuildScripts()
{
	const Project& project = GetProject();
	if (!project.IsLoaded()) return;
	ProjectGenerator::EnsureUpToDate(project);
	std::string error;
	const std::wstring log = project.GetRoot() + L"Build\\msbuild-scripts.log";
	// BuildProjectReferences=false: 엔진 DLL 은 이 에디터가 쓰는 중이라 다시 링크할 수 없음. 스크립트 DLL 만
	// 빌드함 (엔진은 엔진 솔루션에서).
	Log::Info("스크립트 빌드: MSBuild %sScripts (%s|x64) …", project.GetName().c_str(), Log::ToUtf8(ScriptModule::GetConfiguration()).c_str());
	if (!ProjectGenerator::RunMsBuild(project.GetSolutionPath(), project.GetScriptsProjectName(), ScriptModule::GetConfiguration(), log, error, L"/p:BuildProjectReferences=false"))
	{
		Log::Error("스크립트 빌드 실패: %s (로그 %s)", error.c_str(), Log::ToUtf8(log.c_str()).c_str());
		return;
	}
	m_scriptSources = ScriptModule::CountScriptSources(project);
	if (m_playState == PlayState::Editing)
	{
		ReloadScripts();
	}
	else
	{
		Log::Info("스크립트 빌드 완료: 재생을 멈추면 다시 올림");
	}
}

bool EditorApp::ReloadScripts()
{
	if (m_playState != PlayState::Editing || !GetProject().IsLoaded()) return false;
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	// 씬을 문자열로 기록 → 비움(DLL 클래스의 컴포넌트를 모두 파괴) → DLL 교체 → 문자열에서 다시 만듦.
	// ■ Stop 의 스냅샷 복원과 같은 경로. 컴포넌트의 필드는 Reflect 로 저장되므로 새 DLL 에서도 값이 이어짐
	// (필드 이름을 바꾸면 그 값은 기본값이 됨).
	const std::string snapshot = SceneSerializer::SaveToString(scene, engine.GetCamera());
	const int selected = m_editor.GetSelectedObject();
	const bool ok = LoadProjectScripts(true);   // UnloadProjectScripts(씬 비움) → Load
	StatsPanel::SkipLoading();
	if (!SceneSerializer::LoadFromString(scene, engine.GetCamera(), engine.GetAssets(), snapshot, "script reload"))
	{
		Log::Error("스크립트 다시 올리기 뒤 씬을 복원하지 못해 빈 씬으로 시작한다.");
		BuildEmptyScene();
	}
	m_editor.SetSelectedObject(selected < static_cast<int>(scene.GetObjects().size()) ? selected : -1);
	m_history.Rebase(scene);   // 같은 내용으로 다시 만들어졌지만 컴포넌트 순서가 달라졌을 수 있음 — 이력은 두고 기준만 갱신 (ID 는 파일에서 이어짐)
	m_scriptSources = ScriptModule::CountScriptSources(GetProject());
	Log::Info("스크립트 다시 올리기 %s: 컴포넌트 %zu개, 오브젝트 %zu개 복원", ok ? "완료" : "실패", GetScripts().GetTypeNames().size(), scene.GetObjects().size());
	return ok;
}

void EditorApp::PollScripts(float dt)
{
	// 1초마다: 소스 수(배너 표시용)와 DLL 수정 시각. 편집 중이고 새 빌드가 있으면 다시 올림.
	m_scriptPollTimer -= dt;
	if (m_scriptPollTimer > 0.0f || !GetProject().IsLoaded()) return;
	m_scriptPollTimer = 1.0f;
	m_scriptSources = ScriptModule::CountScriptSources(GetProject());
	if (m_playState == PlayState::Editing && GetScripts().HasNewerBuild())
	{
		Log::Info("스크립트 DLL 이 새로 빌드됨: 다시 올림");
		ReloadScripts();
	}
}

// ------------------------------------------------------------------ 재생

void EditorApp::StartPlay()
{
	if (m_playState != PlayState::Editing) return;
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	m_playSnapshot = SceneSerializer::SaveToString(scene, engine.GetCamera());   // 씬 + 카메라. Stop 에서 이것으로 되돌림
	scene.BeginPlay(&engine.GetInput(), &engine.GetCamera(), &engine.GetUI());
	engine.GetRenderer().ResetTemporalHistory();   // 재생 시작에서 스크립트가 오브젝트를 옮겨도 그 차이를 속도로 보지 않음
	ReleaseCullFreeze("재생 시작");
	m_playState = PlayState::Playing;
	m_stepOnce = false;
	size_t behaviours = 0;
	for (const auto& object : scene.GetObjects())
	{
		behaviours += object->GetBehaviours().size();
	}
	Log::Info("재생 시작: 오브젝트 %zu, 컴포넌트 %zu, 스냅샷 %zu 바이트", scene.GetObjects().size(), behaviours, m_playSnapshot.size());
}

void EditorApp::UpdateStatCapture()
{
	// 켜 둔 상태로 재생 중이면 기록. 재생 중에 체크를 켜면 그때부터, 끄면 그때까지 기록하고 파일을 씀.
	const bool want = StatCapture::IsArmed() && m_playState != PlayState::Editing;
	if (!want)
	{
		StatCapture::End();
		return;
	}
	Engine& engine = GetEngine();
	if (!StatCapture::IsRecording())
	{
		const std::string scene = m_editor.scenePath.empty() ? std::string(GetSceneName()) : Log::ToUtf8(std::filesystem::path(m_editor.scenePath).stem().c_str());
		StatCapture::Begin(scene, engine.GetDevice().GetBackendName());
		return;   // 이번 프레임의 Profiler 값은 재생을 누른 프레임 (스냅샷 저장 비용) — 다음 프레임부터 기록
	}
	const Renderer& renderer = engine.GetRenderer();
	const Renderer::Stats& stats = renderer.GetStats();
	StatCapture::FrameInput in;
	in.state = m_playState == PlayState::Playing ? 'P' : 'Z';
	in.vsync = engine.GetDevice().IsVSync();
	in.rawDtMs = engine.GetTime().GetRawDeltaTime() * 1000.0f;
	in.viewWidth = renderer.GetMainViewWidth();
	in.viewHeight = renderer.GetMainViewHeight();
	in.objects = static_cast<uint32_t>(engine.GetScene().GetObjects().size());
	in.draws = stats.draws;
	in.shadowDraws = stats.shadowDraws;
	in.shadowViews = stats.shadowViews;
	in.triangles = stats.triangles;
	in.drawItems = stats.drawItems;
	in.culled = stats.culled;
	in.shadowCulled = stats.shadowCulled;
	in.pipelineSwitches = stats.pipelineSwitches;
	in.instancedBatches = stats.instancedBatches;
	in.particleEmitters = stats.particleEmitters;
	in.particlesSpawned = stats.particlesSpawned;
	in.particleEmittersIdle = stats.particleEmittersIdle;
	in.trails = stats.trails;
	StatCapture::Sample(in);
}

void EditorApp::StopPlay()
{
	if (m_playState == PlayState::Editing) return;
	StatCapture::End();   // 스냅샷 복원(씬 로드) 전에 닫음 — 복원 비용이 기록에 들어가지 않게
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	scene.EndPlay();
	// 스냅샷 복원 = 씬 로드. Renderer 캐시는 메시·재질 포인터를 키로 쓰므로 먼저 버림 (텍스처는 그대로 둠 —
	// 다시 읽을 필요 없음).
	engine.GetRenderer().InvalidateScene(scene, false);
	StatsPanel::SkipLoading();
	const int selected = m_editor.GetSelectedObject();
	if (!SceneSerializer::LoadFromString(scene, engine.GetCamera(), engine.GetAssets(), m_playSnapshot, "play snapshot"))
	{
		Log::Error("재생 스냅샷을 되돌리지 못해 데모 씬으로 돌아간다.");
		LoadSceneMode(SceneMode::Demo);
	}
	m_editor.SetSelectedObject(selected < static_cast<int>(scene.GetObjects().size()) ? selected : -1);   // 오브젝트 순서는 스냅샷과 같음
	m_history.Rebase(scene);                                                                              // 재생 전 씬이 돌아왔으므로 재생 전 이력이 그대로 유효함 (메시·재질 순서가 스냅샷과 같음)
	m_playSnapshot.clear();
	m_playState = PlayState::Editing;
	m_stepOnce = false;
	ReleaseCullFreeze("재생 정지");
	Log::Info("재생 정지: 스냅샷 복원 (오브젝트 %zu)", scene.GetObjects().size());
}

void EditorApp::TogglePause()
{
	if (m_playState == PlayState::Playing)
	{
		m_playState = PlayState::Paused;
		Log::Info("재생 일시정지");
	}
	else if (m_playState == PlayState::Paused)
	{
		m_playState = PlayState::Playing;
		Log::Info("재생 재개");
	}
}

void EditorApp::StepFrame()
{
	if (m_playState == PlayState::Editing) return;
	m_playState = PlayState::Paused;
	m_stepOnce = true;
}

void EditorApp::UpdateCamera(float dt)
{
	const ImGuiIO& io = ImGui::GetIO();
	Input& input = GetEngine().GetInput();
	Camera& camera = GetEngine().GetCamera();

	// 카메라 회전 시작/종료. 시작 여부만 ImGui에 물어봄.
	// 씬 뷰(ImGui 이미지) 위에서만 시작하며,
	// 씬 뷰 안에서는 WantCaptureMouse 가 항상 참이므로 대신 hover 여부를 확인함.
	// 씬 위에서 시작한 드래그는 커서가 UI 패널 위를 지나가도 회전이 계속되어야 하므로 latch로 유지함.
	// 재생 중 게임 카메라 컴포넌트가 카메라를 움직이면 에디터 컨트롤러는 카메라를 건드리지 않음.
	if (m_playState != PlayState::Editing && GetEngine().GetScene().GetPlayContext().cameraDriven)
	{
		EndLook();
		m_lookSmoother.Reset();
		return;
	}

	// 에셋을 끌고 있는 동안은 회전을 시작하지 않음 (드래그 중엔 hover 도 false 지만 의도를 명시하려고 조건을 넣음).
	if (!m_lookActive && input.IsMousePressed(MouseButton::Right) && m_editor.IsSceneViewHovered() && !m_editor.IsGizmoUsing() && !m_editor.IsAssetDragActive())
	{
		BeginLook();
	}
	if (m_lookActive && input.IsMouseReleased(MouseButton::Right))
	{
		EndLook();
	}

	if (m_lookActive)
	{
		m_lookSmoother.Add(input.GetMouseDeltaX() * m_lookSensitivity, input.GetMouseDeltaY() * m_lookSensitivity);

		// 화면 가장자리에서 회전이 멈추지 않도록 커서를 시작점으로 되돌림.
		// SetCursorPos가 만드는 WM_MOUSEMOVE가 델타로 잡히지 않도록 Input에 알림.
		SetCursorPos(m_lookAnchorScreen.x, m_lookAnchorScreen.y);
		POINT client = m_lookAnchorScreen;
		ScreenToClient(GetWindow(), &client);
		input.SetMousePositionSilently(client.x, client.y);
	}
	// 쌓인 회전을 시간에 고르게 나눠 적용함 (LookSmoother). 버튼을 뗀 뒤에도 남은 몫을 마저 냄.
	if (m_lookSmoother.HasPending())
	{
		float yaw = 0.0f, pitch = 0.0f;
		m_lookSmoother.Consume(dt, yaw, pitch);
		camera.Rotate(yaw, pitch);
	}

	// 이동. 텍스트 필드에 입력 중이면 WASD가 UI로 가야 하므로 무시함.
	// 씬 뷰에 포커스가 있거나 커서가 올라가 있을 때만 이동함.
	if (!io.WantTextInput && (m_editor.IsSceneViewFocused() || m_editor.IsSceneViewHovered() || m_lookActive))
	{
		float speed = m_moveSpeed * dt;
		if (input.IsKeyDown(VK_SHIFT))
		{
			speed *= 4.0f;
		}

		float forward = 0.0f, right = 0.0f, up = 0.0f;
		if (input.IsKeyDown('W'))
		{
			forward += speed;
		}
		if (input.IsKeyDown('S'))
		{
			forward -= speed;
		}
		if (input.IsKeyDown('D'))
		{
			right += speed;
		}
		if (input.IsKeyDown('A'))
		{
			right -= speed;
		}
		if (input.IsKeyDown('E'))
		{
			up += speed;
		}
		if (input.IsKeyDown('Q'))
		{
			up -= speed;
		}

		if (forward != 0.0f || right != 0.0f || up != 0.0f)
		{
			camera.Move(forward, right, up);
		}
	}
}

void EditorApp::BeginLook()
{
	if (m_lookActive) return;

	GetCursorPos(&m_lookAnchorScreen);
	// 커서가 창 밖으로 나가도 WM_MOUSEMOVE / WM_RBUTTONUP을 받기 위함.
	// SetCapture는 자기 자신에게도 WM_CAPTURECHANGED를 동기적으로 보낼 수 있으므로
	// (AppBase::MsgProc 참고) m_lookActive를 세우기 전에 호출함.
	SetCapture(GetWindow());

	m_lookActive = true;
	ShowCursor(FALSE);   // 카운터 방식임. EndLook의 ShowCursor(TRUE)와 정확히 짝을 이룸.

	// ImGui Win32 백엔드가 매 프레임 SetCursor로 커서 모양을 바꾸는 것을 막음.
	ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
}

void EditorApp::EndLook()
{
	if (!m_lookActive) return;
	m_lookActive = false;

	ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
	ShowCursor(TRUE);
	SetCursorPos(m_lookAnchorScreen.x, m_lookAnchorScreen.y);
	if (GetCapture() == GetWindow())
	{
		// ReleaseCapture는 WM_CAPTURECHANGED → OnFocusLost → EndLook을 다시 호출함.
		// m_lookActive가 이미 false이므로 위에서 바로 반환됨.
		ReleaseCapture();
	}
}

void EditorApp::OnFocusLost()
{
	// Alt-Tab 또는 캡처 상실 시 호출됨. 커서가 숨겨진 채로 남지 않게 함.
	EndLook();
}

// ------------------------------------------------------------------ 씬 저장/로드

bool EditorApp::SaveSceneFile(const std::wstring& path)
{
	return SceneSerializer::Save(GetEngine().GetScene(), GetEngine().GetCamera(), path);
}

bool EditorApp::LoadSceneFile(const std::wstring& path)
{
	Engine& engine = GetEngine();
	// Renderer 캐시는 포인터를 키로 씀. 그래서 씬을 비우기 전에 버림 (LoadSceneMode 와 같은 순서).
	StatsPanel::SkipLoading();
	engine.GetRenderer().InvalidateScene(engine.GetScene(), true);
	m_editor.ClearSelection();
	if (!SceneSerializer::Load(engine.GetScene(), engine.GetCamera(), engine.GetAssets(), path))
	{
		Log::Error("씬 파일을 읽지 못해 데모 씬으로 돌아간다.");
		LoadSceneMode(SceneMode::Demo);
		return false;
	}
	m_sceneMode = SceneMode::File;
	m_modelStats = ModelStats{};
	// 파일에서 읽은 씬이므로 File 모드로 표시함. 움직임은 씬에 저장된 스크립트·컴포넌트가 재생 중에 맡음.
	Log::Info("씬 전환: File (오브젝트 %zu, 메시 %zu, 재질 %zu, 이미지 %zu)", engine.GetScene().GetObjects().size(), engine.GetScene().GetMeshes().size(), engine.GetScene().GetMaterials().size(), engine.GetScene().GetImageCount());
	ResetHistory();
	return true;
}

// ------------------------------------------------------------------ 새 씬 · 오브젝트 추가/삭제

void EditorApp::BuildEmptyScene()
{
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	engine.GetRenderer().InvalidateScene(scene, true);
	m_editor.ClearSelection();
	scene.Clear();
	m_sceneMode = SceneMode::File;
	m_modelStats = ModelStats{};

	// 바닥 하나, 방향광 하나만 만듦. 나머지는 Hierarchy 의 + 버튼으로 추가함.
	const XMFLOAT4 white(1.0f, 1.0f, 1.0f, 1.0f);
	Mesh* floor = scene.AddMesh(Mesh::CreatePlane(40.0f, 40.0f, 21, 21, white), MeshSource::Plane(40.0f, 40.0f, 21, 21, white));
	Material floorMat;
	floorMat.name = "Floor";
	floorMat.baseColor = XMFLOAT4(0.9f, 0.9f, 0.95f, 1.0f);
	floorMat.roughness = 0.75f;
	floorMat.albedoTexture = "builtin:checker";
	floorMat.uvScale = XMFLOAT2(8.0f, 8.0f);
	floorMat.sampler = SamplerPreset::AnisotropicWrap;
	scene.AddObject(floor, scene.AddMaterial(floorMat), "Floor");
	scene.GetLights().push_back(Light{});
	scene.ambientColor = XMFLOAT3(0.15f, 0.15f, 0.15f);
	scene.clearColor[0] = 0.1f;
	scene.clearColor[1] = 0.1f;
	scene.clearColor[2] = 0.3f;
	scene.clearColor[3] = 1.0f;
	ApplyDefaultEnvironment(scene);   // 새 씬(새 프로젝트의 Main.json 포함)도 HDR 환경을 가짐 (유니티의 기본 Skybox 와 같은 관례)

	scene.environment.shadow = ShadowSettings{};   // 그림자 값은 씬에 있음 (기본값)
	engine.GetCamera().SetLookAt(XMFLOAT3(18.0f, 16.0f, -28.0f), XMFLOAT3(0.0f, 2.0f, 0.0f));
	m_moveSpeed = 10.0f;
	AddCameraObject("Main Camera");   // 새 씬에도 카메라 하나
	Log::Info("씬 전환: New (바닥 1, 방향광 1, 카메라 1)");
	ResetHistory();
}

GameObject& EditorApp::AddCameraObject(const char* name)
{
	Scene& scene = GetEngine().GetScene();
	GameObject& object = scene.AddObject(nullptr, nullptr, name);   // 메시 없음 — 렌더러는 건너뛰고 에디터가 프러스텀 아이콘을 그림
	if (auto* component = dynamic_cast<CameraComponent*>(object.AddBehaviour("CameraComponent")))
	{
		component->SetFromCamera(GetEngine().GetCamera());
	}
	return object;
}

void EditorApp::AddPrimitive(int type)
{
	Scene& scene = GetEngine().GetScene();
	if (type == 4)
	{
		// 카메라 오브젝트. 지금 에디터가 보는 자리에 생성됨 ("Camera 1", "Camera 2" …).
		int count = 1;
		for (const auto& object : scene.GetObjects())
		{
			if (object->GetName().rfind("Camera ", 0) == 0)
			{
				++count;
			}
		}
		const std::string uniqueName = "Camera " + std::to_string(count);
		AddCameraObject(uniqueName.c_str());
		Log::Info("오브젝트 추가: %s (카메라)", uniqueName.c_str());
		return;
	}
	const XMFLOAT4 white(1.0f, 1.0f, 1.0f, 1.0f);
	Mesh* mesh = nullptr;
	const char* name = "Object";
	float y = 0.0f;
	switch (type)
	{
	case 0:
		mesh = scene.AddMesh(Mesh::CreateSphere(1.5f, 32, 16, white), MeshSource::Sphere(1.5f, 32, 16, white));
		name = "Sphere";
		y = 1.5f;
		break;
	case 1:
		mesh = scene.AddMesh(Mesh::CreateCube(3.0f, white), MeshSource::Cube(3.0f, white));
		name = "Cube";
		y = 1.5f;
		break;
	case 2:
		mesh = scene.AddMesh(Mesh::CreateCylinder(1.5f, 1.0f, 4.0f, 24, 4, white), MeshSource::Cylinder(1.5f, 1.0f, 4.0f, 24, 4, white));
		name = "Cylinder";
		y = 2.0f;
		break;
	default:
		mesh = scene.AddMesh(Mesh::CreatePlane(10.0f, 10.0f, 2, 2, white), MeshSource::Plane(10.0f, 10.0f, 2, 2, white));
		name = "Plane";
		y = 0.01f;
		break;
	}

	// 기본 재질: 씬에 "Default" 가 있으면 재사용하고, 없으면 하나 만듦.
	const Material* material = nullptr;
	for (const auto& m : scene.GetMaterials())
	{
		if (m->name == "Default")
		{
			material = m.get();
		}
	}
	if (material == nullptr)
	{
		Material defaultMat;
		defaultMat.name = "Default";
		defaultMat.baseColor = XMFLOAT4(0.75f, 0.75f, 0.8f, 1.0f);
		defaultMat.roughness = 0.5f;
		material = scene.AddMaterial(defaultMat);
	}

	// 이름에는 "Sphere 1", "Sphere 2" ... 처럼 번호를 붙임.
	int count = 1;
	for (const auto& object : scene.GetObjects())
	{
		if (object->GetName().rfind(name, 0) == 0)
		{
			++count;
		}
	}
	const std::string uniqueName = std::string(name) + " " + std::to_string(count);
	scene.AddObject(mesh, material, uniqueName.c_str()).GetTransform().SetPosition(0.0f, y, 0.0f);
	// 오브젝트를 추가해도 씬 모드는 유지함 (삭제할 때만 File 로 바꿈 — DeleteObject).
	Log::Info("오브젝트 추가: %s", uniqueName.c_str());
}

int EditorApp::AddUIElement(int kind, int parentIndex)
{
	Scene& scene = GetEngine().GetScene();
	const auto uniqueName = [&scene](const char* base)
	{
		int count = 1;
		for (const auto& object : scene.GetObjects())
		{
			if (object->GetName().rfind(base, 0) == 0)
			{
				++count;
			}
		}
		return std::string(base) + " " + std::to_string(count);
	};
	const auto findEventSystem = [&scene]()
	{
		for (const auto& object : scene.GetObjects())
		{
			if (object->GetBehaviour<UIEventSystem>() != nullptr) return true;
		}
		return false;
	};
	const auto addEventSystem = [&]() -> GameObject&
	{
		GameObject& es = scene.AddObject(nullptr, nullptr, "EventSystem");
		es.AddBehaviour("UIEventSystem");
		return es;
	};
	const auto addCanvas = [&]() -> GameObject&
	{
		// CanvasScaler 기본값: Scale With Screen Size, 기준 1920×1080, match 0 (가로 맞춤. 유니티 기본 match 도 0)
		GameObject& canvas = scene.AddObject(nullptr, nullptr, uniqueName("Canvas").c_str());
		canvas.AddBehaviour("Canvas");
		canvas.AddBehaviour("CanvasScaler");
		// 키보드·패드 내비게이션과 Cancel 은 EventSystem 이 설정을 가짐 — 첫 캔버스와 함께 하나 (유니티와 같음)
		if (!findEventSystem())
		{
			addEventSystem();
		}
		return canvas;
	};

	if (kind == 8)
	{
		if (findEventSystem())
		{
			Log::Warn("UI 추가: EventSystem 이 이미 있음 (첫 것만 씀)");
		}
		GameObject& es = addEventSystem();
		return static_cast<int>(scene.IndexOf(&es));
	}
	if (kind == 0)
	{
		GameObject& canvas = addCanvas();
		Log::Info("UI 추가: %s", canvas.GetName().c_str());
		return static_cast<int>(scene.IndexOf(&canvas));
	}

	// Image·Text·위젯: 선택한 오브젝트가 캔버스 아래면 그 자식, 아니면 첫 캔버스 루트, 없으면 캔버스부터
	GameObject* parent = scene.GetObject(parentIndex < 0 ? SIZE_MAX : static_cast<size_t>(parentIndex));
	if (parent == nullptr || !UISystem::IsUnderCanvas(*parent))
	{
		parent = nullptr;
		for (const auto& object : scene.GetObjects())
		{
			const GameObject* canvasObject = nullptr;
			if (UISystem::FindCanvas(*object, &canvasObject) != nullptr && canvasObject == object.get())
			{
				parent = object.get();
				break;
			}
		}
	}
	if (parent == nullptr)
	{
		parent = &addCanvas();
	}
	if (kind >= 3)
	{
		GameObject& widget = AddUIWidget(kind, *parent, uniqueName);
		Log::Info("UI 추가: %s (부모 %s)", widget.GetName().c_str(), parent->GetName().c_str());
		return static_cast<int>(scene.IndexOf(&widget));
	}
	const bool text = kind == 2;
	GameObject& image = scene.AddObject(nullptr, nullptr, uniqueName(text ? "Text" : "Image").c_str());
	Behaviour* rt = image.AddBehaviour("RectTransform");   // 가운데 앵커, 100×100 (Text 는 160×30 — 유니티 기본)
	if (text)
	{
		if (RectTransform* r = dynamic_cast<RectTransform*>(rt))
		{
			r->sizeDelta = XMFLOAT2(160.0f, 30.0f);
		}
		image.AddBehaviour("UIText");
	}
	else
	{
		image.AddBehaviour("UIImage");
	}
	image.SetParent(parent);
	Log::Info("UI 추가: %s (부모 %s)", image.GetName().c_str(), parent->GetName().c_str());
	return static_cast<int>(scene.IndexOf(&image));
}

GameObject& EditorApp::AddUIWidget(int kind, GameObject& parent, const std::function<std::string(const char*)>& uniqueName)
{
	Scene& scene = GetEngine().GetScene();
	// 자식 하나: RectTransform (앵커 min·max, 피벗, 위치, sizeDelta)
	const auto child = [&scene](GameObject& owner, const char* name, XMFLOAT2 anchorMin, XMFLOAT2 anchorMax, XMFLOAT2 sizeDelta, XMFLOAT2 position = XMFLOAT2(0.0f, 0.0f), XMFLOAT2 pivot = XMFLOAT2(0.5f, 0.5f)) -> GameObject&
	{
		GameObject& o = scene.AddObject(nullptr, nullptr, name);
		RectTransform* rt = dynamic_cast<RectTransform*>(o.AddBehaviour("RectTransform"));
		rt->anchorMin = anchorMin;
		rt->anchorMax = anchorMax;
		rt->sizeDelta = sizeDelta;
		rt->anchoredPosition = position;
		rt->pivot = pivot;
		o.SetParent(&owner);
		return o;
	};
	const auto panel = [](GameObject& o, XMFLOAT4 color, bool raycast = true) -> UIImage&
	{
		UIImage* image = dynamic_cast<UIImage*>(o.AddBehaviour("UIImage"));
		image->texture = "builtin:ui-panel";
		image->type = UIImage::Sliced;
		image->borderLeft = image->borderRight = image->borderTop = image->borderBottom = 12.0f;
		image->color = color;
		image->raycastTarget = raycast;
		return *image;
	};
	const auto label = [](GameObject& o, const char* text, int alignment, int fontSize) -> UIText&
	{
		UIText* t = dynamic_cast<UIText*>(o.AddBehaviour("UIText"));
		t->text = text;
		t->alignment = alignment;
		t->fontSize = fontSize;
		t->color = XMFLOAT4(0.196f, 0.196f, 0.196f, 1.0f);
		t->raycastTarget = false;   // 누름은 부모 위젯이 받음
		return *t;
	};
	const XMFLOAT2 center(0.5f, 0.5f);
	const XMFLOAT2 zero(0.0f, 0.0f), one(1.0f, 1.0f);
	const XMFLOAT4 white(1.0f, 1.0f, 1.0f, 1.0f);

	if (kind == 3)   // Button: 160×30, 가운데 글자
	{
		GameObject& root = child(parent, uniqueName("Button").c_str(), center, center, XMFLOAT2(160.0f, 30.0f));
		panel(root, white);
		root.AddBehaviour("UIButton");
		label(child(root, "Text", zero, one, zero), "Button", UIText::MiddleCenter, 18);
		return root;
	}
	if (kind == 4)   // Toggle: 왼쪽 상자 + 체크 + 글자
	{
		GameObject& root = child(parent, uniqueName("Toggle").c_str(), center, center, XMFLOAT2(160.0f, 20.0f));
		UIToggle* toggle = dynamic_cast<UIToggle*>(root.AddBehaviour("UIToggle"));
		toggle->targetGraphic = "Background";
		toggle->graphic = "Background/Checkmark";
		GameObject& background = child(root, "Background", XMFLOAT2(0.0f, 1.0f), XMFLOAT2(0.0f, 1.0f), XMFLOAT2(20.0f, 20.0f), XMFLOAT2(10.0f, -10.0f));
		panel(background, white);
		panel(child(background, "Checkmark", zero, one, XMFLOAT2(-8.0f, -8.0f)), XMFLOAT4(0.2f, 0.2f, 0.2f, 1.0f), false);
		label(child(root, "Label", zero, one, XMFLOAT2(-28.0f, 0.0f), XMFLOAT2(14.0f, 0.0f)), "Toggle", UIText::MiddleLeft, 16).color = white;
		return root;
	}
	if (kind == 5)   // Slider: 배경 막대 + 채움 + 손잡이 (Fill·Handle 앵커는 Slider 가 정함)
	{
		GameObject& root = child(parent, uniqueName("Slider").c_str(), center, center, XMFLOAT2(160.0f, 20.0f));
		UISlider* slider = dynamic_cast<UISlider*>(root.AddBehaviour("UISlider"));
		slider->fillRect = "Fill Area/Fill";
		slider->handleRect = "Handle Slide Area/Handle";
		slider->targetGraphic = "Handle Slide Area/Handle";
		panel(child(root, "Background", XMFLOAT2(0.0f, 0.25f), XMFLOAT2(1.0f, 0.75f), zero), XMFLOAT4(0.8f, 0.8f, 0.8f, 1.0f));
		GameObject& fillArea = child(root, "Fill Area", XMFLOAT2(0.0f, 0.25f), XMFLOAT2(1.0f, 0.75f), XMFLOAT2(-20.0f, 0.0f));
		panel(child(fillArea, "Fill", zero, one, XMFLOAT2(10.0f, 0.0f)), XMFLOAT4(0.35f, 0.6f, 1.0f, 1.0f), false);
		GameObject& handleArea = child(root, "Handle Slide Area", zero, one, XMFLOAT2(-20.0f, 0.0f));
		panel(child(handleArea, "Handle", zero, one, XMFLOAT2(20.0f, 0.0f)), white);
		return root;
	}
	if (kind == 6)   // Scroll View: 배경 + 마스크 뷰포트 + 세로 레이아웃 내용 + 세로 스크롤바
	{
		GameObject& root = child(parent, uniqueName("Scroll View").c_str(), center, center, XMFLOAT2(220.0f, 220.0f));
		panel(root, XMFLOAT4(1.0f, 1.0f, 1.0f, 0.39f));
		UIScrollRect* scroll = dynamic_cast<UIScrollRect*>(root.AddBehaviour("UIScrollRect"));
		scroll->content = "Viewport/Content";
		scroll->viewport = "Viewport";
		scroll->verticalScrollbar = "Scrollbar Vertical";
		GameObject& viewport = child(root, "Viewport", zero, one, XMFLOAT2(-17.0f, 0.0f), zero, XMFLOAT2(0.0f, 1.0f));
		viewport.AddBehaviour("UIRectMask");
		GameObject& content = child(viewport, "Content", XMFLOAT2(0.0f, 1.0f), one, XMFLOAT2(0.0f, 300.0f), zero, XMFLOAT2(0.0f, 1.0f));
		UIVerticalLayout* layout = dynamic_cast<UIVerticalLayout*>(content.AddBehaviour("UIVerticalLayout"));
		layout->paddingLeft = layout->paddingRight = layout->paddingTop = layout->paddingBottom = 4;
		layout->spacing = 4.0f;
		layout->controlChildHeight = false;   // 자식 높이는 자기 sizeDelta
		content.AddBehaviour("UIContentSizeFitter");   // 세로 = 자식 높이 합
		GameObject& bar = child(root, "Scrollbar Vertical", XMFLOAT2(1.0f, 0.0f), one, XMFLOAT2(17.0f, 0.0f), zero, one);
		panel(bar, XMFLOAT4(0.25f, 0.25f, 0.25f, 1.0f));
		UIScrollbar* scrollbar = dynamic_cast<UIScrollbar*>(bar.AddBehaviour("UIScrollbar"));
		scrollbar->handleRect = "Sliding Area/Handle";
		scrollbar->targetGraphic = "Sliding Area/Handle";
		GameObject& area = child(bar, "Sliding Area", zero, one, XMFLOAT2(-6.0f, -6.0f));
		panel(child(area, "Handle", zero, one, zero), XMFLOAT4(0.85f, 0.85f, 0.85f, 1.0f));
		return root;
	}
	// Panel: 부모를 꽉 채우는 반투명 판
	GameObject& root = child(parent, uniqueName("Panel").c_str(), zero, one, zero);
	panel(root, XMFLOAT4(1.0f, 1.0f, 1.0f, 0.39f));
	return root;
}

void EditorApp::PlaceModel(const std::wstring& relativePath, const XMFLOAT3& position)
{
	Engine& engine = GetEngine();
	Scene& scene = engine.GetScene();
	// 첫 드롭은 동기적으로 파싱함 (Sponza 는 수 초 걸림). 두 번째부터는 AssetManager 캐시를 쓰므로 즉시 처리됨.
	const Model* model = engine.GetAssets().GetModel(relativePath);
	if (model == nullptr || !model->IsValid())
	{
		Log::Error("모델을 놓지 못함: %s", Log::ToUtf8(relativePath.c_str()).c_str());
		return;
	}

	// 바닥면(bounds.min.y)이 놓은 점에 닿게 함. 헬멧 씬(BuildModelScene)과 같은 규칙임.
	Transform placement;
	placement.SetPosition(position.x, position.y - model->bounds.min.y, position.z);
	const size_t first = scene.GetObjects().size();
	const size_t created = scene.AddModel(*model, placement);   // 같은 모델을 다시 놓으면 씬에 이미 있는 메시·재질을 공유함 (오브젝트만 늘어남)

	// 이름: "<파일명> N" (노드가 여럿이면 루트의 이름).
	// 번호는 AddPrimitive 처럼 같은 접두어를 가진 오브젝트 수로 정함.
	std::string stem = Log::ToUtf8(relativePath.c_str());
	stem = stem.substr(stem.find_last_of("\\/") + 1);
	const size_t dot = stem.find_last_of('.');
	if (dot != std::string::npos && dot > 0)
	{
		stem = stem.substr(0, dot);
	}
	int count = 1;
	for (size_t i = 0; i < first; ++i)
	{
		if (scene.GetObjects()[i]->GetName().rfind(stem + " ", 0) == 0)
		{
			++count;
		}
	}
	const std::string prefix = stem + " " + std::to_string(count);
	// 노드가 여럿이면 Scene::AddModel 이 빈 루트(첫 오브젝트)를 만들고 노드를 그 자식으로 둔다.
	// 루트가 "<파일명> N" 이고 자식은 노드 이름 그대로
	// (이전의 "<파일명> N/<노드명>" 접두어는 트리에서 중복이라 뺌). 노드 하나면 그 오브젝트가 "<파일명> N".
	if (created > 0)
	{
		scene.GetObjects()[first]->SetName(prefix);
	}
	// 모델의 조명(glTF KHR_lights_punctual)을 배치 변환으로 옮겨 씬 조명에 더함. 씬 조명은 오브젝트에 붙지 않으므로
	// 놓은 뒤 루트를 옮겨도 조명은 그 자리에 남음. 같은 모델을 다시 놓으면 조명도 다시 더해짐.
	if (!model->lights.empty())
	{
		const XMMATRIX world = placement.GetLocalMatrix();
		std::vector<Light>& lights = scene.GetLights();
		lights.reserve(lights.size() + model->lights.size());
		for (const ModelLight& source : model->lights)
		{
			Light light = source.light;
			XMStoreFloat3(&light.position, XMVector3TransformCoord(XMLoadFloat3(&source.light.position), world));
			XMVECTOR direction = XMVector3TransformNormal(XMLoadFloat3(&source.light.direction), world);
			if (XMVectorGetX(XMVector3LengthSq(direction)) > 1e-12f)
			{
				XMStoreFloat3(&light.direction, XMVector3Normalize(direction));
			}
			lights.push_back(light);
		}
		Log::Info("모델 조명 %zu 개를 씬에 더함 (씬 조명 %zu 개)", model->lights.size(), lights.size());
	}
	// 모델을 놓아도 씬 모드는 바꾸지 않음 (삭제할 때만 File 로 바꿈 — DeleteObject).
	m_modelStats = model->stats;
	m_editor.SetSelectedObject(created > 0 ? static_cast<int>(first) : -1);   // 루트(또는 유일한 노드)를 선택 — 기즈모로 모델 전체를 옮길 수 있음
	Log::Info("모델 배치: %s ×%zu at (%.2f, %.2f, %.2f)", prefix.c_str(), created, position.x, position.y, position.z);
}

void EditorApp::DeleteObject(int index)
{
	Scene& scene = GetEngine().GetScene();
	auto& objects = scene.GetObjects();
	if (index < 0 || index >= static_cast<int>(objects.size())) return;
	Log::Info("오브젝트 삭제: %s", objects[index]->GetName().c_str());
	scene.RemoveObject(static_cast<size_t>(index));   // 메시·재질은 씬이 계속 소유함 (다른 오브젝트가 쓸 수 있으므로)
	if (m_sceneMode == SceneMode::Demo)
	{
		m_sceneMode = SceneMode::File;
	}
}
