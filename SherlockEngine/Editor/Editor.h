#pragma once
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <string>
#include <DirectXMath.h>
#include "Editor/ContentBrowser.h"
#include "Editor/GameBuilder.h"
#include "Editor/ModelMaterialReload.h"
#include "App/AppBase.h"   // Project
#include <vector>
#include "Scene/Camera.h"   // 카메라 미리보기용 임시 카메라
#include "UI/UISystem.h"     // ElementGeometry (Rect 툴)

class Engine;
class Scene;
class Camera;
class GameObject;
class RectTransform;
class UISystem;
struct ModelStats;

// 에디터 UI. ImGui Dockspace 위의 창들: Scene(오프스크린 씬 뷰 + ImGuizmo + 클릭 선택), Hierarchy,
// Inspector(Transform·재질 편집), Render Settings(백엔드·PSO 통계·디버그 뷰·그림자), Lights, Materials, Stats, Console.
//
// 소유하지 않음: 씬·카메라·렌더러는 Engine 의 것이고, 씬 전환·저장·로드는 콜백으로 앱(EditorApp)에 넘김.
// 패널은 데이터를 "편집"하는 쪽이지 "소유"하는 쪽이 아님 (DebugUI 의 규칙과 같음).
class Editor
{
public:
	struct Callbacks
	{
		std::function<void(int)> switchScene;   // 0 데모 (헬멧·Sponza 는 메뉴에서 뺌 — 프로젝트의 Scenes\DamagedHelmet.json·Sponza.json 을 콘텐츠 브라우저에서 엶. 1·2 는 F11 순환·--scene 용으로 남김)
		std::function<bool(const std::wstring&)> saveScene;
		std::function<bool(const std::wstring&)> loadScene;
		std::function<void()> newScene;          // 바닥만 있는 새 씬
		std::function<void(int)> addPrimitive;   // 0 구, 1 큐브, 2 원기둥, 3 평면 — 원점 위에 기본 재질로 생성. 4 카메라 오브젝트 (11-C, 현재 에디터 시점 그대로)
		std::function<void(int)> deleteObject;   // 오브젝트 인덱스
		// 게임 UI (docs/features/ui-canvas/ui-canvas-plan.html).
		// kind: 0 Canvas, 1 Image, 2 Text, 3~8 위젯 (Editor.cpp 의 kWidgets 순서).
		// parentIndex 가 캔버스 아래 오브젝트면 그 자식으로, 아니면 첫 캔버스 아래 (없으면 캔버스부터 만듦).
		// 새 오브젝트가 선택됨.
		std::function<void(int kind, int parentIndex)> addUI;
		// 콘텐츠 브라우저. 모델(Assets 상대 경로)을 position 에 놓음 — 모델의 바닥면이 position.y 에 닿도록.
		std::function<void(const std::wstring& relativePath, const DirectX::XMFLOAT3& position)> placeModel;
		// 재생. 상태(스냅샷·Scene::BeginPlay)는 앱이 갖고, 에디터는 버튼과 표시만 담당함.
		std::function<void()> play;          // Editing → Playing (씬 스냅샷)
		std::function<void()> pauseToggle;   // Playing ↔ Paused
		std::function<void()> stop;          // → Editing (스냅샷 복원)
		std::function<void()> stepFrame;     // Paused 에서 한 프레임
		// 프로젝트. Project 는 앱(AppBase)이 갖고, 에디터는 런처·메뉴만 담당함.
		std::function<bool(const std::wstring& pathOrDir)> openProject;
		std::function<bool(const std::wstring& parentDir, const std::string& name, std::string& error)> newProject;   // 폴더·솔루션·기본 씬을 만든 뒤 엶
		std::function<void()> buildScripts;                                                                           // 프로젝트 스크립트 DLL 을 MSBuild 로 빌드하고 다시 올림
		std::function<bool()> saveProject;                                                                            // .sherlock 저장 (시작 씬 등)
		// 되돌리기와 오브젝트 명령. 구조를 바꾸는 명령(추가·삭제·모델·프리팹·불러오기·복제)은 앱이 명령 큐에 넣었다가
		// 위젯을 모두 그린 뒤(OnGUI 끝)에 실행함 — 그리는 도중에 오브젝트 벡터가 바뀌지 않게 하려는 것임.
		// 그래서 호출한 직후에는 결과가 아직 없음: 새 오브젝트의 선택·상태 메시지는 명령이 실행될 때 앱이
		// Editor::SetSelectedObject / SetMessage 로 정함.
		std::function<void()> undo;
		std::function<void()> redo;
		std::function<void(int)> duplicateObject;   // 오브젝트 인덱스. 복제본은 원본과 같은 부모 아래 생기고 선택됨
		std::function<void(int)> savePrefab;        // 오브젝트 인덱스 → <프로젝트 Assets>\Prefabs\<이름>.prefab
		std::function<void(const std::wstring& relativePath, const DirectX::XMFLOAT3& position)> instantiatePrefab;
		// 이름 붙은 되돌리기 한 단계로 실행 (앱의 명령 큐 → RunCommand). 모델에서 재질 다시 읽기가 씀
		std::function<void(const std::string& label, std::function<void()> run)> command;
	};

	struct HistoryInfo   // 앱이 매 프레임 넣어 주는 표시용 정보 (Edit 메뉴)
	{
		bool canUndo = false;
		bool canRedo = false;
		std::string undoLabel;
		std::string redoLabel;
		size_t steps = 0;
		size_t bytes = 0;
	};

	struct ProjectInfo   // 앱이 매 프레임 넣어 주는 표시용 정보
	{
		bool loaded = false;
		std::string name;
		std::string startScene;
		std::wstring root;
		std::wstring solutionPath;
		// 프로젝트 스크립트 DLL 상태 (Core/ScriptModule.h)
		size_t scriptSources = 0;            // Scripts\**\*.cpp 개수
		bool scriptsLoaded = false;          // <이름>Scripts.dll 이 올라와 있음
		size_t scriptTypes = 0;              // 그 DLL 이 등록한 컴포넌트 수
		uint32_t scriptReloads = 0;          // 이번 실행에서 올린 횟수 (첫 로드 포함)
		bool scriptsPendingReload = false;   // 새 빌드가 있지만 재생 중이라 정지 뒤에 올림
		std::string scriptsError;            // 마지막 로드 실패 사유 (예: 아직 빌드하지 않음)
		std::wstring scriptsDll;             // DLL 경로
		bool hasSolution = false;
	};

	enum class PlayState : uint8_t
	{
		Editing,
		Playing,
		Paused
	};

	Editor();

	// 프레임마다 ImGui::NewFrame 뒤에 호출. 도킹 레이아웃·메뉴·모든 창을 그림.
	void Draw(Engine& engine, const char* sceneName, const ModelStats& modelStats, const Callbacks& callbacks);

	// ---- 씬 뷰 상태 (앱의 카메라 컨트롤러가 참조함) ----
	bool IsSceneViewHovered() const { return m_sceneHovered; }
	bool IsSceneViewFocused() const { return m_sceneFocused; }
	bool IsGizmoUsing() const { return m_gizmoUsing || m_rectDrag.active; }   // Rect 툴 드래그도 (되돌리기 한 단계로 묶음)
	// 씬 이미지의 왼쪽 위 (창 클라이언트 좌표 = ImGui 화면 좌표, 멀티 뷰포트 아님).
	// 자동화가 씬 뷰 픽셀 → 창 좌표로 바꿀 때
	float GetSceneImageX() const { return m_sceneImageX; }
	float GetSceneImageY() const { return m_sceneImageY; }
	// 자동화용 가짜 포인터 (씬 뷰 픽셀 좌표). Rect 툴과 씬 뷰 클릭 선택이 ImGui 마우스 대신 이것을 읽음
	void SetToolPointer(bool active, float x, float y, bool down, bool shift = false, bool alt = false, bool ctrl = false)
	{
		m_toolPointer.active = active;
		m_toolPointer.x = x;
		m_toolPointer.y = y;
		m_toolPointer.down = down;
		m_toolPointer.shift = shift;
		m_toolPointer.alt = alt;
		m_toolPointer.ctrl = ctrl;
	}
	void SetGizmoOperation(int operation) { m_gizmoOperation = operation; }
	// 재부모화. UI 요소(RectTransform)면 화면 사각형이 그대로 있도록 새 부모 기준 값을 다시 계산
	// (Hierarchy 드롭·자동화가 같이 씀)
	static bool ReparentKeepingUI(const UISystem* ui, GameObject& child, GameObject* parent);
	uint32_t GetSceneViewWidth() const { return m_sceneWidth; }
	uint32_t GetSceneViewHeight() const { return m_sceneHeight; }

	int GetSelectedObject() const { return m_selected; }
	// 선택은 인덱스(m_selected)로 쓰지만 ID 로도 기억함 — 오브젝트가 지워지거나 되돌리기·재생 중 Destroy 로
	// 순서가 바뀌어도 같은 오브젝트를 따라감.
	// 밖에서 인덱스를 바꾸면(SetSelectedObject) 다음 프레임에 그 오브젝트의 ID 가 새 선택이 됨.
	void SetSelectedObject(int index)
	{
		m_selected = index;
		m_selectedPrev = -2;
	}
	void ClearSelection()
	{
		m_selected = -1;
		m_selectedPrev = -2;
		m_selectedLight = -1;
	}
	uint64_t GetSelectedId() const { return m_selectedId; }
	int GetSelectedLight() const { return m_selectedLight; }
	// 씬 뷰 조명 아이콘: All = 전부, SelectedOnly = 고른 조명 하나만
	// (조명이 수천 개인 씬에서 화면·GUI 시간을 덜 먹게).
	// SelectedOnly 에서는 클릭 선택도 그 아이콘만 대상이므로 조명은 Lights 패널에서 고름. Gizmo 메뉴에서 바꿈
	enum class LightIconMode
	{
		All = 0,
		SelectedOnly = 1
	};
	void SetLightIconMode(LightIconMode mode) { m_lightIconMode = mode; }
	void SetShowUI(bool show) { m_showUI = show; }   // 씬 뷰 툴바 "UI" (자동 검증 --show-ui=0)
	void SetInspectorScroll(float y) { m_inspectorScroll = y; }   // 자동 검증 --inspector-scroll: 인스펙터를 y px 로 (음수 = 맨 아래) 매 프레임 스크롤 — 긴 인스펙터 아래쪽 컴포넌트 스크린샷용
	void SetMessage(const std::string& message) { m_lastMessage = message; }   // 메뉴 바의 상태 문구. 명령 큐에서 실행된 명령이 결과를 알릴 때 씀
	// 자동 검증용: 클릭과 같은 코드 경로로 (u, v) 픽셀의 오브젝트를 고름.
	int PickAt(Scene& scene, const Camera& camera, float u, float v) const { return Pick(scene, camera, u, v); }
	// 드롭 위치를 구함. (u, v) 광선이 오브젝트 AABB 에 맞으면 그 교점(반환 = 오브젝트 인덱스),
	// 아니면 y = 0 바닥면과의 교점(반환 −1). 둘 다 아니면(하늘을 보며 놓은 경우) 광선을 따라 10 단위 떨어진 점.
	// 드롭 코드와 --drop-uv 자동 검증이 함께 씀.
	int RaycastScene(Scene& scene, const Camera& camera, float u, float v, DirectX::XMFLOAT3& outPoint) const;

	// 콘텐츠 브라우저의 에셋을 끌고 있는 동안 참. 이때 앱의 카메라 컨트롤러는 RMB 룩을 시작하지 않음.
	bool IsAssetDragActive() const { return m_assetDragActive; }
	ContentBrowser& GetContentBrowser() { return m_contentBrowser; }
	void FocusContentBrowser()
	{
		showContentBrowser = true;
		m_focusContentBrowserFrames = 3;
	}   // 도킹 탭을 앞으로 가져옴 (자동 검증 스크린샷용)

	bool showConsole = true;
	bool showContentBrowser = true;
	PlayState playState = PlayState::Editing;   // 앱이 매 프레임 넣어 줌 (표시용)
	float timeScale = 1.0f;                     // 씬 뷰 툴바의 슬라이더. 앱이 읽어 dt 에 곱함
	ProjectInfo project;                        // 앱이 매 프레임 넣어 줌
	HistoryInfo history;                        // 앱이 매 프레임 넣어 줌
	std::string* projectStartScene = nullptr;   // Project Settings 팝업이 편집하는 시작 씬 (앱의 Project::startScene)
	void OnProjectChanged();                    // 앱이 프로젝트를 열거나 바꾼 뒤 호출: 브라우저·선택·경로 초기화
	void ShowLauncher() { m_openLauncher = true; }
	float cameraMoveSpeed = 10.0f;   // Render Settings 의 카메라 패널이 편집하고 앱의 컨트롤러가 읽음
	std::wstring scenePath;          // 저장/로드 경로 (메뉴의 텍스트 필드)

private:
	void DrawMenuBar(Engine& engine, const Callbacks& callbacks);
	void BuildDefaultLayout(uint32_t dockspaceId);
	void DrawSceneView(Engine& engine, const Callbacks& callbacks);
	void DrawHierarchy(Engine& engine, const Callbacks& callbacks);
	void DrawHierarchyNode(Scene& scene, GameObject& object, const std::unordered_map<const GameObject*, int>& indexOf);   // 트리 항목 하나 (재귀)
	void DrawInspector(Engine& engine, const Callbacks& callbacks);
	// 모델에서 재질 다시 읽기 (stage5-plan 3.3): 인스펙터 버튼이 Prepare 한 결과를 보여 주고 고른 필드를 적용하는 창
	void DrawMaterialReloadWindow(Engine& engine, const Callbacks& callbacks);
	void DrawRenderSettings(Engine& engine);
	void DrawStats(Engine& engine, const char* sceneName, const ModelStats& modelStats);
	void DrawGizmo(Engine& engine, float x, float y, float width, float height);
	// 씬 뷰의 픽셀 (0..1 정규화) 을 지나는 광선으로 가장 가까운 오브젝트를 고름. 없으면 -1. outDistance = 월드 거리.
	int Pick(Scene& scene, const Camera& camera, float u, float v, float* outDistance = nullptr) const;

	void DrawContentBrowser(Engine& engine, const Callbacks& callbacks);
	void DrawDropGhost(Engine& engine, float x, float y, float width, float height, const AssetDragPayload& asset, const DirectX::XMFLOAT3& point, int hitObject);
	void HandleAssetDrop(Engine& engine, const Callbacks& callbacks, const AssetDragPayload& asset, const DirectX::XMFLOAT3& point, int hitObject);
	void PlaceModelFromAsset(Engine& engine, const Callbacks& callbacks, const std::wstring& relativePath, const DirectX::XMFLOAT3& position);
	void LoadSceneFromAsset(const Callbacks& callbacks, const std::wstring& relativePath);
	void DrawPlayControls(const Callbacks& callbacks);
	void DrawComponents(Engine& engine, GameObject& object);
	void DrawCameraGizmos(Engine& engine, float x, float y, float width, float height);   // 씬 안의 카메라 오브젝트 프러스텀
	void DrawUISelection(Engine& engine, float x, float y);                                // 선택한 UI 요소의 사각형 테두리 (화면 공간 캔버스)
	// 7단계 Rect 툴 (툴바 Rect, T).
	// 화면 공간 캔버스 아래 선택한 요소의 핸들·피벗·앵커를 그리고 드래그를 처리함. 누름을 가져가면 true
	bool DrawRectTool(Engine& engine, float x, float y, bool editing);
	void NudgeSelectedUI(Engine& engine);                                                  // 방향키 1 (Shift 10) 캔버스 단위
	bool PickUI(Engine& engine, float px, float py);                                       // 씬 뷰 픽셀의 UI 요소 선택 (같은 자리 반복이면 아래 것). 골랐으면 true
	void DrawWorldCanvasOutlines(Engine& engine);                                           // World 캔버스 루트의 사각형을 3D 선으로
	struct ToolMouse
	{
		float x = 0.0f, y = 0.0f;   // 씬 뷰 픽셀
		bool down = false, pressed = false, released = false;
		bool shift = false, alt = false, ctrl = false;
	};
	ToolMouse GetToolMouse() const;
	// 조명 선택·이동. 조명은 GameObject 가 아니라 Scene::GetLights() 의 값이라
	// m_selectedLight(인덱스)로 따로 선택함 (m_selected 와 배타적).
	// 되돌리기는 SaveEditState 가 조명도 직렬화하므로
	// 기즈모를 잡은 동안 busy 로 잡히는 것만으로 한 단계가 만들어짐.
	void DrawFreezeOverlay(Engine& engine, float x, float y, float width, float height);                            // 컬링 고정 디버그: 고정 카메라 절두체·캐스케이드 와이어 (고정 중일 때만)
	void DrawLightIcons(Engine& engine, float x, float y, float width, float height);                               // 씬 뷰의 조명 아이콘 (Point 원 / Spot 원뿔 / Directional 화살표)
	void DrawLightGizmo(Engine& engine, float x, float y, float width, float height);                               // 선택한 조명의 이동(Point·Spot)·회전(Spot·Directional) 기즈모
	int PickLight(Engine& engine, float mouseX, float mouseY, float x, float y, float width, float height) const;   // 마우스 가까이 있는 아이콘의 조명 인덱스, 없으면 -1
	void SelectLight(int index);
	int m_selectedLight = -1;
	LightIconMode m_lightIconMode = LightIconMode::All;
	int m_selectedLightPrev = -1;                                                          // 지난 프레임 끝의 m_selectedLight (Lights 패널에서 바뀐 것을 SyncSelection 이 알아채려고)
	bool m_openSelectedLight = false;                                                      // 다음 Lights 패널 그리기에서 그 노드를 펼침
	void DrawCameraPreview(Engine& engine, float x, float y, float width, float height);   // 선택한 카메라의 시점을 우측 하단에 표시
	Camera m_previewCamera;                                                                // 선택한 CameraComponent 의 자세를 복사해 Renderer 에 넘김 (Render 까지 살아 있어야 함)
	char m_newScriptName[64] = {};                                                         // Inspector 의 New Script 팝업
	std::string m_newScriptError;
	// File > Build Game...
	void DrawBuildPopup();
	bool m_openBuildPopup = false;
	// 프로젝트 런처·설정
	void DrawLauncher(Engine& engine, const Callbacks& callbacks);
	void DrawProjectSettingsPopup(const Callbacks& callbacks);
	void DrawProjectBanner(const Callbacks& callbacks);
	bool m_openLauncher = false;
	bool m_openProjectSettings = false;
	char m_newProjectName[48] = "MyGame";
	std::wstring m_newProjectParent;
	std::string m_launcherMessage;
	GameBuilder::Options m_buildOptions;
	std::vector<std::string> m_buildScenes;
	std::string m_buildMessage;

	ContentBrowser m_contentBrowser;
	bool m_assetDragActive = false;
	// 몇 프레임 동안 SetWindowFocus 를 반복함. 첫 프레임에는 뒤이어 처음 나타나는 창(Console)이 포커스를
	// 가져가기 때문임.
	int m_focusContentBrowserFrames = 0;

	bool m_sceneHovered = false;
	bool m_sceneFocused = false;
	bool m_gizmoUsing = false;
	uint32_t m_sceneWidth = 0;
	uint32_t m_sceneHeight = 0;
	int m_selected = -1;
	std::vector<uint64_t> m_outlineIds;   // 선택 외곽선으로 넘기는 id (프레임마다 다시 채움, 할당 재사용)
	int m_selectedPrev = -2;   // 지난 프레임 끝의 m_selected. -2 = "밖에서 바꿨으니 인덱스에서 ID 를 다시 구하라"
	uint64_t m_selectedId = 0;
	ModelMaterialReload::Result m_materialReload;
	bool m_materialReloadOpen = false;
	void SyncSelection(Scene& scene);
	int m_gizmoOperation = 0;    // 0 이동, 1 회전, 2 크기, 3 Rect (UI 요소. 그 밖의 오브젝트는 이동)
	float m_sceneImageX = 0.0f, m_sceneImageY = 0.0f;
	struct ToolPointer
	{
		bool active = false;
		float x = 0.0f, y = 0.0f;
		bool down = false, prevDown = false;
		bool shift = false, alt = false, ctrl = false;
	} m_toolPointer;
	struct RectDrag
	{
		bool active = false;
		int mode = 0;               // 0 이동, 1 크기(핸들), 2 피벗, 3 앵커
		int hx = 0, hy = 0;         // 핸들 방향 (-1, 0, 1)
		int anchor = 0;             // 앵커 삼각형 (0 min·min, 1 max·min, 2 max·max, 3 min·max)
		uint64_t objectId = 0;
		bool moved = false;
		float startX = 0.0f, startY = 0.0f;   // 씬 뷰 픽셀
		DirectX::XMFLOAT2 startAnchoredPosition{}, startSizeDelta{}, startPivot{}, startAnchorMin{}, startAnchorMax{};
	} m_rectDrag;
	bool m_prevToolDown = false;
	UISystem::ElementGeometry m_rectStartGeometry;   // 드래그 시작 때의 사각형 (매 프레임 여기서 다시 계산)
	float m_lastUIPickX = -1000.0f, m_lastUIPickY = -1000.0f;
	UISystem* m_hierarchyUI = nullptr;   // DrawHierarchy 동안 (UI 오브젝트 재부모화 때 화면 사각형 유지)
	bool m_gizmoWorld = false;   // 기본 로컬(오브젝트 축). 툴바의 Local/World 로 고름
	float m_inspectorScroll = -1.0e9f;   // SetInspectorScroll. −1e9 = 쓰지 않음
	bool m_showUI = true;        // 편집 중 씬 뷰에 화면 공간 UI 를 그릴지 (툴바 "UI"). 재생 중에는 늘 그림
	bool m_layoutBuilt = false;
	char m_pathBuffer[260] = {};
	std::string m_lastMessage;
};
