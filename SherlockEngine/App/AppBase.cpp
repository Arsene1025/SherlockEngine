#include "pch.h"
#include "App/AppBase.h"
#include "Core/Log.h"
#include "Core/UsageLog.h"
#include "Core/Paths.h"
#include "Core/Profiler.h"
#include <imgui.h>
#include <imgui_impl_win32.h>
#include <ImGuizmo.h>
#include <windowsx.h>   // GET_X_LPARAM / GET_Y_LPARAM
#include <shellapi.h>   // CommandLineToArgvW
#include <algorithm>

using namespace DirectX;   // 이 파일 안에서만

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

AppBase* g_appBase = nullptr;
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	// 소멸 중이거나 아직 생성 전이면 g_appBase가 없음. DestroyWindow가 보내는 WM_DESTROY도 이 경로로 들어옴.
	if (g_appBase == nullptr)
	{
		return ::DefWindowProc(hWnd, msg, wParam, lParam);
	}
	return g_appBase->MsgProc(hWnd, msg, wParam, lParam);
}

AppBase::AppBase()
{
	g_appBase = this;
}

AppBase::~AppBase()
{
	// 창을 먼저 파괴함. DestroyWindow는 WM_DESTROY를 동기적으로 보내므로 이때 g_appBase가 아직 살아 있어야 함.
	if (m_mainWindow != nullptr)
	{
		DestroyWindow(m_mainWindow);
		m_mainWindow = nullptr;
	}
	g_appBase = nullptr;

	UsageLog::Stop();   // 엔진 종료에 걸리는 시간이 요약에 섞이지 않게 먼저 끝냄

	// 초기화한 것만 이 순서로 정리함: Engine(Device·ImGui 렌더러) → ImGui Win32 → ImGui 컨텍스트 → Logger.
	m_engine.Shutdown();
	if (m_guiWin32Initialized)
	{
		ImGui_ImplWin32_Shutdown();
	}
	if (m_guiContextCreated)
	{
		ImGui::DestroyContext();
	}
	Log::Info("종료.");
	Log::Shutdown();
	if (m_comInitialized)
	{
		CoUninitialize();
	}
}

void AppBase::ApplyRenderPathOptions(RenderSettings& settings)
{
	const auto flag = [](const wchar_t* name, bool& value)
	{
		const std::wstring option = GetCommandLineOption(name);
		if (!option.empty())
		{
			value = option != L"0";
		}
	};
	flag(L"deferred", settings.deferred);                      // 디퍼드 (2단계)
	flag(L"clustered", settings.clustered);                    // 클러스터드 라이팅 (3b)
	flag(L"cluster-gpu", settings.clusterGpu);                 // 클러스터 비닝을 컴퓨트로 (docs/features/deferred-clustered-ssao/gpu-cluster-binning-record.html)
	flag(L"cluster-tiles", settings.clusterGpuTiles);          // GPU 비닝의 타일 단계 (0 = 1단계 비닝, 비교 측정용)
	flag(L"shadow-priority", settings.shadowPriority);         // 그림자 타일 우선순위 (3a)
	flag(L"instancing", settings.instancing);                  // 인스턴싱 (docs/features/rhi-features/rhi-features-plan.html 3단계, 0 = 비교 측정용)
	flag(L"gpu-culling", settings.gpuCulling);                 // GPU 컬링 (4단계, 메인 뷰 인스턴스 배치를 컴퓨트로 컬링 + 간접 드로우)
	flag(L"occlusion-culling", settings.occlusionCulling);     // 가림 컬링 (메인 뷰 G-buffer, 2단계 Hi-Z)
	flag(L"verify-gpu-culling", settings.verifyGpuCulling);    // GPU 컬링 결과를 리드백해 CPU 컬링 수와 비교 (로그)
	flag(L"mesh-lod", settings.meshLod);                       // 메시 LOD (docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html, 0 = 연결 무시, 비교용)
	flag(L"lod-fade", settings.lodFade);                       // 메시 LOD 크로스페이드 (2단계, 0 = farDistance 에서 바로 바꿈)
	flag(L"draw-list-cache", settings.drawListCache);          // 그리기 목록 캐시 (docs/features/draw-list-cache/draw-list-cache-plan.html, 0 = 매 프레임 전부 다시 만듦)
	flag(L"trails", settings.trails);                          // 검 궤적 (docs/features/sword-trail/sword-trail-plan.html, 0 = 기록·그리기 안 함)
	flag(L"hair-deferred", settings.hairDeferred);            // 머리카락을 G-buffer 로 (stage5-plan 3.7)
	flag(L"sss-transmission", settings.sssTransmission);      // 피부 투과 (docs/features/character-materials/character-materials-stage5-plan.html 3.2)
	flag(L"sss-rect", settings.sssRect);                      // SSS 블러를 피부 화면 사각형으로 (stage5-plan 3.6)
	flag(L"sss", settings.sss);                                // 피부 SSS (docs/features/character-materials/character-materials-plan.html, 0 = 피부도 일반 계산)
	flag(L"hair-dither", settings.hairDither);                 // 머리카락 디더 알파 (docs/features/character-materials/character-materials-plan.html, 0 = 알파 컷아웃)
	flag(L"lightning", settings.lightning);                    // 낙뢰 (docs/features/lightning/lightning-plan.html, 0 = 시간·그리기·번쩍임 안 함)
	flag(L"lightning-flash", settings.lightningFlash);         // 낙뢰 조명 번쩍임 (2단계, 0 = 띠만)
	flag(L"lightning-pre-taa", settings.lightningPreTaa);      // 측정용: 번개 띠를 TAA 앞에 그림 (TAA 가 지우는 정도 비교)
	flag(L"verify-draw-list-cache", settings.verifyDrawListCache);   // 캐시 결과를 같은 프레임에 다시 만든 결과와 비트 대조 (로그)
	const std::wstring ssao = GetCommandLineOption(L"ssao");   // SSAO (5단계) — 씬 값 덮어쓰기
	if (!ssao.empty())
	{
		settings.ssaoOverride = ssao != L"0" ? 1 : 0;
	}
	const std::wstring sssWidth = GetCommandLineOption(L"sss-width");   // 피부 SSS 폭 배율 (1 = 커널 mm 를 월드 mm 그대로)
	if (!sssWidth.empty())
	{
		settings.sssWidth = static_cast<float>(_wtof(sssWidth.c_str()));
	}
	const std::wstring sssSamples = GetCommandLineOption(L"sss-samples");   // 피부 SSS 표본 수 (방향마다, 5~25 홀수)
	if (!sssSamples.empty())
	{
		settings.sssSamples = _wtoi(sssSamples.c_str());
	}
	const std::wstring motionBlur = GetCommandLineOption(L"motion-blur");   // 모션 블러 — 씬 값 덮어쓰기
	if (!motionBlur.empty())
	{
		settings.motionBlurOverride = motionBlur != L"0" ? 1 : 0;
	}
	const std::wstring motionBlurFps = GetCommandLineOption(L"motion-blur-fps");   // 모션 블러 기준 fps (0 = 맞추지 않음) — 씬 값 덮어쓰기
	if (!motionBlurFps.empty())
	{
		settings.motionBlurFpsOverride = static_cast<float>(_wtof(motionBlurFps.c_str()));
	}
	const std::wstring frameDt = GetCommandLineOption(L"frame-dt");   // 모션 블러 보정용 프레임 시간 고정 (검증용, 초)
	if (!frameDt.empty())
	{
		settings.frameDeltaOverride = static_cast<float>(_wtof(frameDt.c_str()));
	}
	const std::wstring taa = GetCommandLineOption(L"taa");   // TAA — 씬 값 덮어쓰기
	if (!taa.empty())
	{
		settings.taaOverride = taa != L"0" ? 1 : 0;
	}
	flag(L"taa-jitter", settings.taaJitter);                              // TAA 지터 (검증용으로 끔)
	const std::wstring taaVelocityFeedback = GetCommandLineOption(L"taa-velocity-feedback");   // TAA 비중을 속도로 고름 — 씬 값 덮어쓰기
	if (!taaVelocityFeedback.empty())
	{
		settings.taaVelocityFeedbackOverride = taaVelocityFeedback != L"0" ? 1 : 0;
	}
	const std::wstring taaFlicker = GetCommandLineOption(L"taa-flicker");   // TAA 깜빡임 감지 — 씬 값 덮어쓰기
	if (!taaFlicker.empty())
	{
		settings.taaFlickerOverride = taaFlicker != L"0" ? 1 : 0;
	}
	flag(L"taa-flicker-debug", settings.taaFlickerDebug);   // TAA 결과 대신 깜빡임 값 표시
	flag(L"specular-aa", settings.specularAA);   // 스페큘러 AA (좁은 하이라이트의 깜빡임)
	// 피사계 심도 (docs/features/dof/dof-plan.html) — 씬 값 덮어쓰기 (저장하지 않음)
	const std::wstring dof = GetCommandLineOption(L"dof");
	if (!dof.empty())
	{
		settings.dofOverride = dof != L"0" ? 1 : 0;
	}
	const auto number = [](const wchar_t* name, float& value)
	{
		const std::wstring option = GetCommandLineOption(name);
		if (!option.empty())
		{
			value = static_cast<float>(_wtof(option.c_str()));
		}
	};
	number(L"taa-feedback", settings.taaFeedbackOverride);                 // TAA 고정 비중 (속도 비중을 끈 경우)
	number(L"taa-feedback-still", settings.taaFeedbackStillOverride);     // TAA 정지 픽셀 비중
	number(L"taa-feedback-moving", settings.taaFeedbackMovingOverride);   // TAA 빠른 픽셀 비중
	number(L"taa-feedback-speed", settings.taaFeedbackSpeedOverride);     // TAA 빠른 비중에 닿는 속도 (픽셀/프레임)
	number(L"specular-aa-variance", settings.specularAAVariance);         // 스페큘러 AA 분산 σ²
	number(L"specular-aa-max", settings.specularAAMax);                   // 스페큘러 AA 상한 κ (α² 에 더하는 최대)
	number(L"taa-filter", settings.taaFilterOverride);                    // TAA 이번 프레임 재구성 필터 폭 (픽셀, 0 = 끔)
	number(L"taa-filter-min", settings.taaFilterMinBlendOverride);        // TAA 재구성 필터 최소 섞기 (0 = 깜빡이는 픽셀에만, 1 = 모든 픽셀)
	number(L"taa-flicker-gamma", settings.taaFlickerGammaOverride);      // TAA 깜빡이는 픽셀의 클립 상자 최대 배율
	// TSR 식 누적·업스케일 (docs/features/tsr/tsr-plan.html) — 저장하지 않음
	number(L"render-scale", settings.renderScale);       // 메인 뷰 렌더 배율 (0.25~1). 1 보다 작으면 TSR 이 출력 크기로 올림
	number(L"tsr-reactive", settings.tsrReactive);       // 반응 마스크 배율 (0 = 끔)
	number(L"tsr-mip-bias", settings.tsrMipBias);        // 재질 밉 바이어스에 더하는 값 (log2(배율) + 이 값)
	flag(L"tsr-lock", settings.tsrLock);                  // 잠금 (가는 선·점)
	flag(L"tsr-depth", settings.tsrDepthClip);            // 깊이 거절 (드러난 곳)
	const std::wstring tsr = GetCommandLineOption(L"tsr");   // 0 = 옛 TAA, 1 = TSR (씬 값 덮어쓰기)
	if (!tsr.empty())
	{
		settings.taaModeOverride = tsr != L"0" ? 1 : 0;
	}
	const std::wstring tsrDebug = GetCommandLineOption(L"tsr-debug");   // 0 끔, 1 잠금, 2 깊이 거절, 3 반응, 4 깜빡임
	if (!tsrDebug.empty())
	{
		settings.tsrDebug = std::clamp(_wtoi(tsrDebug.c_str()), 0, 4);
	}
	number(L"dof-fstop", settings.dofFStopOverride);   // 조리개 값 N
	number(L"dof-focus", settings.dofFocusOverride);   // 수동 초점 거리 (m)
	number(L"dof-speed", settings.dofSpeedOverride);   // 초점이 다가가는 빠르기 (1/초, 0 = 바로)
	const std::wstring focusMode = GetCommandLineOption(L"dof-focus-mode");   // manual|point|object (또는 0|1|2)
	if (!focusMode.empty())
	{
		settings.dofFocusModeOverride = focusMode == L"point" ? 1 : (focusMode == L"object" ? 2 : (focusMode == L"manual" ? 0 : std::clamp(_wtoi(focusMode.c_str()), 0, 2)));
	}
	const std::wstring focusPoint = GetCommandLineOption(L"dof-focus-point");   // u,v (화면 UV, v 아래로)
	if (!focusPoint.empty())
	{
		swscanf_s(focusPoint.c_str(), L"%f,%f", &settings.dofFocusPointOverrideX, &settings.dofFocusPointOverrideY);
	}
	const std::wstring focusObject = GetCommandLineOption(L"dof-focus-object");   // 이름 (씬에서 이 이름의 첫 오브젝트)
	if (!focusObject.empty())
	{
		settings.dofFocusObjectName = Log::ToUtf8(focusObject.c_str());
	}
	const std::wstring fit = GetCommandLineOption(L"dof-fit");   // 오브젝트 앞뒤 끝에 조리개 값을 맞춤
	if (!fit.empty())
	{
		settings.dofFitOverride = fit != L"0" ? 1 : 0;
	}
	const std::wstring rings = GetCommandLineOption(L"dof-rings");   // 모으기 고리 수 2~4
	if (!rings.empty())
	{
		settings.dofRingsOverride = std::clamp(_wtoi(rings.c_str()), 2, 4);
	}
	// 화면 공간 반사 (docs/features/puddle-water/puddle-water-plan.html) — 씬 값 덮어쓰기 (저장하지 않음)
	const std::wstring ssr = GetCommandLineOption(L"ssr");
	if (!ssr.empty())
	{
		settings.ssrOverride = ssr != L"0" ? 1 : 0;
	}
	const std::wstring ssrSteps = GetCommandLineOption(L"ssr-steps");   // 선형 진행 걸음 수 8~128
	if (!ssrSteps.empty())
	{
		settings.ssrStepsOverride = std::clamp(_wtoi(ssrSteps.c_str()), 8, 128);
	}
	number(L"ssr-roughness", settings.ssrRoughnessOverride);   // 거칠기 상한
	number(L"ssr-thickness", settings.ssrThicknessOverride);   // 두께 (m)
	const std::wstring oceanTime = GetCommandLineOption(L"ocean-time");   // 바다 파도 시간 고정 (검증용, 초)
	if (!oceanTime.empty())
	{
		settings.oceanTimeOverride = static_cast<float>(_wtof(oceanTime.c_str()));
	}
	const std::wstring rainTime = GetCommandLineOption(L"rain-time");     // 비 시간 고정 + 젖음 바로 목표값 (검증용, 초)
	if (!rainTime.empty())
	{
		settings.rainTimeOverride = static_cast<float>(_wtof(rainTime.c_str()));
	}
	// 웅덩이 파동 (docs/features/puddle-water/puddle-water-plan.html 4.5) — 검증용, 저장하지 않음
	const std::wstring rainWaves = GetCommandLineOption(L"rain-waves");
	if (!rainWaves.empty())
	{
		settings.rainWavesOverride = rainWaves != L"0" ? 1 : 0;
	}
	const std::wstring waveStep = GetCommandLineOption(L"rain-wave-step");   // 1 = 프레임마다 정확히 한 걸음
	settings.rainWaveFixedStep = !waveStep.empty() && waveStep != L"0";
	const std::wstring waveTest = GetCommandLineOption(L"rain-wave-test");   // circle | pulse
	if (waveTest == L"circle") settings.rainWaveTest = 1;
	else if (waveTest == L"pulse") settings.rainWaveTest = 2;
	const std::wstring waveAt = GetCommandLineOption(L"rain-wave-test-at");   // x,z (월드 m)
	if (!waveAt.empty())
	{
		float x = 0.0f;
		float z = 0.0f;
		if (swscanf_s(waveAt.c_str(), L"%f,%f", &x, &z) == 2)
		{
			settings.rainWaveTestX = x;
			settings.rainWaveTestZ = z;
		}
	}
	number(L"rain-wave-halflife", settings.rainWaveHalfLifeOverride);   // 반감기 (초)
	// 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html) —
	// 0 = 끔 (b0 프로브 수 0, 찍지 않음). 비교·검증용, 저장하지 않음
	const std::wstring probes = GetCommandLineOption(L"reflection-probes");
	if (!probes.empty())
	{
		settings.reflectionProbes = probes != L"0";
	}
	const std::wstring recapture = GetCommandLineOption(L"reflection-probe-recapture");   // 1 = 매 프레임 다시 찍음 (비용 측정)
	settings.probeRecaptureEveryFrame = !recapture.empty() && recapture != L"0";
	// 디퍼드 데칼 (docs/features/decal/decal-plan.html) — 0 = 데칼 패스를 건너뜀 (비교·검증용, 저장하지 않음)
	const std::wstring decals = GetCommandLineOption(L"decals");
	if (!decals.empty())
	{
		settings.decals = decals != L"0";
	}
}

std::wstring AppBase::GetCommandLineOption(const wchar_t* name)
{
	std::wstring result;
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (argv == nullptr) return result;
	const std::wstring prefix = std::wstring(L"--") + name + L"=";
	for (int i = 1; i < argc; ++i)
	{
		if (_wcsnicmp(argv[i], prefix.c_str(), prefix.size()) == 0)
		{
			result = argv[i] + prefix.size();
		}
	}
	LocalFree(argv);
	return result;
}

std::wstring AppBase::GetDefaultProjectDir()
{
	if (!Paths::HasEngineSourceTree()) return L"";
	// 엔진 루트 = <repo>\SherlockEngine 폴더 → <repo>\Projects\SherlockTestScenes 폴더
	// (주석 끝의 백슬래시는 줄 연속으로 처리되므로 피함)
	const std::wstring engine = Paths::GetEngineRoot();
	const size_t slash = engine.find_last_of(L'\\', engine.size() - 2);
	if (slash == std::wstring::npos) return L"";
	return engine.substr(0, slash + 1) + L"Projects\\SherlockTestScenes\\";
}

void AppBase::ResolveProject()
{
	std::wstring path = GetCommandLineOption(L"project");
	if (path.empty())
	{
		path = Project::FindUpwards(Paths::GetExecutableDir(), 3);   // Binaries\Debug\ 에서는 프로젝트 폴더를, 배포 폴더에서는 같은 폴더의 .sherlock 을 찾음
	}
	if (path.empty())
	{
		path = GetDefaultProjectDir();
	}
	if (path.empty()) return;
	OpenProject(path);
}

bool AppBase::OpenProject(const std::wstring& pathOrDir)
{
	Project project;
	if (!project.Load(pathOrDir)) return false;
	m_project = project;
	Paths::SetEngineRoot(m_project.engineRoot);
	Paths::SetProjectRoot(m_project.GetRoot());
	return true;
}

bool AppBase::LoadProjectScripts(bool hotReload)
{
	UnloadProjectScripts();
	if (!m_project.IsLoaded()) return false;
	const std::wstring name(m_project.GetName().begin(), m_project.GetName().end());
	std::wstring path = Paths::GetExecutableDir() + name + L"Scripts.dll";   // 패키지된 게임: exe 옆
	if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
	{
		path = ScriptModule::GetDllPath(m_project);
	}
	if (!m_scripts.Load(path, hotReload))
	{
		const size_t sources = ScriptModule::CountScriptSources(m_project);
		if (sources > 0)
		{
			Log::Warn("프로젝트 '%s' 의 스크립트 DLL 을 올리지 못함 (%s). 스크립트 %zu개는 빌드한 뒤에 쓸 수 있음.", m_project.GetName().c_str(), m_scripts.GetLastError().c_str(), sources);
		}
		return false;
	}
	return true;
}

void AppBase::UnloadProjectScripts()
{
	if (!m_scripts.IsLoaded()) return;
	// DLL 의 클래스로 만든 컴포넌트가 남아 있으면 FreeLibrary 뒤에 소멸자·vtable 이 사라진 코드를 가리킴.
	// 그래서 씬을 먼저 비움.
	// Renderer 캐시는 메시·재질 포인터를 키로 쓰므로 Scene::Clear 전에 버림 (텍스처는 남김).
	m_engine.GetRenderer().InvalidateScene(m_engine.GetScene(), false);
	m_engine.GetScene().Clear();
	m_scripts.Unload();
}

bool AppBase::LoadConfig()
{
	// Logger 보다 먼저 실행됨 (로그 파일 경로를 여기서 읽음). 그래서 이 함수는 로그를 남기지 않고 결과만 돌려줌.
	const std::wstring path = Paths::GetAssetPath(L"Config\\engine.ini");
	const bool loaded = m_config.LoadFromFile(path);

	// 실행 인자로 덮어쓰기: --backend=, --scene=, --gpu-validation= 은 짧은 이름을 그대로 쓰고,
	// 그 밖에는 일반형 --section.key=value 를 씀.
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (argv != nullptr)
	{
		for (int i = 1; i < argc; ++i)
		{
			const std::wstring arg = argv[i];
			if (arg.size() < 3 || arg[0] != L'-' || arg[1] != L'-') continue;

			const size_t equals = arg.find(L'=');
			if (equals == std::wstring::npos) continue;

			std::string key = Log::ToUtf8(arg.substr(2, equals - 2).c_str());
			const std::string value = Log::ToUtf8(arg.substr(equals + 1).c_str());
			if (key == "backend")
			{
				key = "engine.backend";
			}
			else if (key == "scene")
			{
				key = "engine.scene";
			}
			else if (key == "gpu-validation")
			{
				key = "engine.gpuvalidation";
			}
			m_config.Set(key, value);
		}
		LocalFree(argv);
	}
	m_screenWidth = m_config.GetInt("engine.width", 1280);
	m_screenHeight = m_config.GetInt("engine.height", 720);
	if (m_screenWidth < 64)
	{
		m_screenWidth = 64;
	}
	if (m_screenHeight < 64)
	{
		m_screenHeight = 64;
	}
	return loaded;
}

void AppBase::InitLogger()
{
	Log::InitDesc desc;
	desc.console = m_config.GetBool("log.console", true);
	// Windows 서브시스템이라 콘솔이 없음. 에디터의 Console 창과 로그 파일이 있으므로
	// 검은 콘솔 창은 띄우지 않음. 명령줄에서 실행하면 여전히 부모 콘솔에 붙음. 필요하면 engine.ini 에서
	// log.allocConsole = true 로 설정.
	desc.allocConsole = m_config.GetBool("log.allocConsole", false);
	const std::string file = m_config.GetString("log.file", "Logs\\SherlockEngine.log");
	if (!file.empty())
	{
		std::wstring wide(file.begin(), file.end());   // 경로는 ASCII 라고 가정 (설정 파일에 우리가 넣은 값)
		for (wchar_t& c : wide)
		{
			if (c == L'/')
			{
				c = L'\\';
			}
		}
		desc.filePath = Paths::GetExecutableDir() + wide;
	}
	Log::Level level = Log::Level::Info;
	if (Log::ParseLevel(m_config.GetString("log.level", "info"), level))
	{
		desc.minLevel = level;
	}
	Log::Init(desc);
}

bool AppBase::Initialize()
{
	// COM 을 명시적으로 초기화함. DirectXTex 의 WIC(PNG/JPG 읽기, 스크린샷 저장)가 COM 팩토리를 만들기 때문임.
	// 에디터에서는 ImGui 쪽에서 COM 이 우연히 초기화되어 동작했지만,
	// 게임 런타임(ImGui 없음)에서는 텍스처 로드가 E_NOINTERFACE 로 실패했음.
	const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	m_comInitialized = SUCCEEDED(com);
	if (FAILED(com) && com != RPC_E_CHANGED_MODE)
	{
		Log::Warn("CoInitializeEx 실패 (0x%08X)", static_cast<unsigned>(com));
	}

	ResolveProject();   // 설정(engine.ini)보다 먼저 호출 — 에셋 루트가 여기서 정해짐
	const bool configLoaded = LoadConfig();
	InitLogger();
	if (m_project.IsLoaded())
	{
		Log::Info("프로젝트 루트: %s (엔진 루트 %s%s)", Log::ToUtf8(Paths::GetProjectRoot().c_str()).c_str(), Log::ToUtf8(Paths::GetEngineRoot().c_str()).c_str(), Paths::HasEngineSourceTree() ? "" : ", 배포");
	}
	else
	{
		Log::Info("프로젝트 없음: 엔진 콘텐츠만 (%s)", Log::ToUtf8(Paths::GetEngineAssetRoot().c_str()).c_str());
	}
	if (configLoaded)
	{
		Log::Info("설정 파일: %s (%zu 항목)", Log::ToUtf8(m_config.GetPath().c_str()).c_str(), m_config.GetAll().size());
	}
	else
	{
		Log::Warn("설정 파일 Assets\\Config\\engine.ini 를 찾지 못해 기본값으로 실행.");
	}
	if (!m_config.GetErrors().empty())
	{
		Log::Warn("설정 파일 파싱 오류:\n%s", m_config.GetErrors().c_str());
	}

	if (!InitMainWindow()) return false;

	// ImGui 컨텍스트는 Engine 보다 먼저 만듦 (Engine 이 렌더러 백엔드를 붙이기 때문).
	// Win32 백엔드는 Engine 초기화 뒤에 붙임.
	// 게임 런타임(WantsGUI false)은 컨텍스트를 만들지 않음 → Engine 도 ImGui 렌더러 백엔드를 건너뜀.
	if (WantsGUI() && !InitGUI()) return false;

	Engine::Desc desc;
	desc.windowHandle = m_mainWindow;
	desc.width = m_screenWidth;
	desc.height = m_screenHeight;
	if (!m_engine.Initialize(m_config, desc)) return false;

	if (WantsGUI())
	{
		if (!ImGui_ImplWin32_Init(m_mainWindow))
		{
			Log::Error("ImGui Win32 백엔드 초기화 실패");
			return false;
		}
		m_guiWin32Initialized = true;
	}

	// 프로젝트 스크립트 DLL. 씬을 만들기 전에 올려야 씬 파일의 스크립트 컴포넌트를 만들 수 있음.
	// 에디터는 복사본을 올려(핫리로드) 실행 중에 다시 빌드할 수 있게 하고, 게임은 원본을 그대로 올림.
	if (m_project.IsLoaded())
	{
		LoadProjectScripts(WantsGUI());
	}

	if (!OnInitialize()) return false;

	// --fixed-dt=<초>: 프레임마다 같은 시간만큼 진행
	// (자동 검증에서 실행마다 같은 프레임 = 같은 장면. docs/features/tsr/tsr-plan.html 0단계)
	if (const std::wstring fixedDt = GetCommandLineOption(L"fixed-dt"); !fixedDt.empty())
	{
		m_engine.GetTime().forcedDeltaTime = static_cast<float>(_wtof(fixedDt.c_str()));
		Log::Info("고정 시간 간격 %.6f 초 (--fixed-dt)", static_cast<double>(m_engine.GetTime().forcedDeltaTime));
	}

	// 자동 검증 모드(--exit-after)에서는 포커스를 가져오지 않음.
	// 사용자가 다른 창(게임 등)을 쓰는 중일 수 있기 때문임.
	if (GetCommandLineOption(L"exit-after").empty())
	{
		SetForegroundWindow(m_mainWindow);
	}
	return true;
}

int AppBase::Run()
{
	MSG msg = { 0 };
	while (WM_QUIT != msg.message)
	{
		if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
		{
			TranslateMessage(&msg);
			DispatchMessage(&msg);
			continue;
		}

		// 시간·프로파일러·ImGui 렌더러 프레임 시작. ImGui 프레임은 Update보다 먼저 엶:
		// io.WantCaptureMouse/Keyboard 는 ImGui::NewFrame 에서 갱신되므로,
		// 그 뒤에 Update 가 읽어야 "이번 프레임" 값을 얻음.
		const float dt = m_engine.BeginFrame();
		m_engine.GetInput().PollGamepad();   // 게임패드는 메시지가 없어 프레임마다 읽음
		const bool gui = m_guiWin32Initialized;   // 게임 런타임에는 ImGui 프레임이 없음
		if (gui)
		{
			ImGui_ImplWin32_NewFrame();
			ImGui::NewFrame();
			ImGuizmo::BeginFrame();
		}

		{
			ProfileScope scope("Update");
			Time& time = m_engine.GetTime();
			while (time.ConsumeFixedStep())
			{
				OnFixedUpdate(time.GetFixedStep());
			}
			OnUpdate(dt);
		}

		if (gui)
		{
			ProfileScope scope("GUI");
			OnGUI();   // 앱(에디터)이 창을 직접 만듦. 도킹 공간도 앱에서 만듦.
			ImGui::Render();
		}

		m_engine.Render();
		m_engine.EndFrame();
		UsageLog::OnFrame();
	}
	return 0;
}

LRESULT AppBase::MsgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	// ImGui Win32 백엔드가 준비되기 전이나 종료된 뒤에는 메시지를 넘기면 안 됨.
	if (m_guiWin32Initialized && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam))
	{
		return true;
	}
	Input& input = m_engine.GetInput();
	switch (msg)
	{
	// ---- 입력 공급. ImGui가 소비하는지와 무관하게 항상 넣음 (Input.h 참고). ----
	case WM_KEYDOWN:
	case WM_SYSKEYDOWN:   // Alt 조합. break 뒤 DefWindowProc로 넘어가야 Alt+F4가 동작함.
		input.OnKeyDown(static_cast<uint32_t>(wParam));
		// F10 은 혼자 눌러도 WM_SYSKEYDOWN 으로 오고, DefWindowProc 가 메뉴 모드에 들어가 다음 키 입력을 삼킴.
		if (wParam == VK_F10) return 0;
		break;
	case WM_KEYUP:
	case WM_SYSKEYUP:
		input.OnKeyUp(static_cast<uint32_t>(wParam));
		if (wParam == VK_F10) return 0;
		break;
	case WM_LBUTTONDOWN: input.OnMouseButton(MouseButton::Left, true); break;
	case WM_LBUTTONUP:   input.OnMouseButton(MouseButton::Left, false); break;
	case WM_RBUTTONDOWN: input.OnMouseButton(MouseButton::Right, true); break;
	case WM_RBUTTONUP:   input.OnMouseButton(MouseButton::Right, false); break;
	case WM_MBUTTONDOWN: input.OnMouseButton(MouseButton::Middle, true); break;
	case WM_MBUTTONUP:   input.OnMouseButton(MouseButton::Middle, false); break;
	case WM_MOUSEMOVE:
		// LOWORD/HIWORD가 아니라 GET_X_LPARAM 을 씀. 캡처 중에는 창 밖 좌표가 음수로 오기 때문임.
		input.OnMouseMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		break;
	case WM_MOUSEWHEEL:
		input.OnMouseWheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA);
		break;
	case WM_KILLFOCUS:
		// Alt-Tab 중에 키를 떼면 KeyUp이 오지 않으므로 입력 상태를 전부 초기화함.
		input.OnFocusLost();
		OnFocusLost();
		break;
	case WM_CAPTURECHANGED:
		// lParam은 캡처를 새로 얻은 창임. 자기 자신이면 캡처 상실이 아님 (BeginLook 의 SetCapture).
		if (reinterpret_cast<HWND>(lParam) != hwnd)
		{
			input.OnCaptureLost();
			OnFocusLost();
		}
		break;

	case WM_EXITSIZEMOVE:
		UsageLog::SkipFrame();   // 창을 끄는 동안 메인 루프가 멈춘 시간을 끊김으로 세지 않음
		break;
	case WM_SIZE:
		// 엔진 초기화 전(맨 처음 시작할 때)에는 Resize를 호출하지 않음
		if (m_engine.IsInitialized() && wParam != SIZE_MINIMIZED)
		{
			m_engine.OnResize(LOWORD(lParam), HIWORD(lParam));
		}
		break;

	case WM_DESTROY:
		::PostQuitMessage(0);
		return 0;
	}
	return ::DefWindowProc(hwnd, msg, wParam, lParam);
}

bool AppBase::InitMainWindow()
{
	WNDCLASSEX wc = { sizeof(WNDCLASSEX), CS_CLASSDC, WndProc, 0L, 0L, GetModuleHandle(NULL),
					  NULL, NULL, NULL, NULL, L"SherlockEngine", NULL };
	if (!RegisterClassEx(&wc))
	{
		Log::Error("RegisterClassEx() 실패");
		return false;
	}

	// 클라이언트 영역이 width x height 가 되도록 창 크기를 다시 계산함.
	RECT wr = { 0, 0, m_screenWidth, m_screenHeight };
	AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, false);

	// 자동 검증 모드에서는 창을 화면 밖에 비활성 상태로 만듦 —
	// 스크린샷은 Device 리드백으로 찍으므로 창이 보일 필요가 없음.
	const bool automation = !GetCommandLineOption(L"exit-after").empty();
	const int windowX = automation ? -3000 : 100;
	m_mainWindow = CreateWindow(wc.lpszClassName, GetWindowTitle(), WS_OVERLAPPEDWINDOW, windowX, 100, wr.right - wr.left, wr.bottom - wr.top, NULL, NULL, wc.hInstance, NULL);
	if (!m_mainWindow)
	{
		Log::Error("CreateWindow() 실패");
		return false;
	}
	ShowWindow(m_mainWindow, automation ? SW_SHOWNOACTIVATE : SW_SHOWDEFAULT);
	UpdateWindow(m_mainWindow);
	return true;
}

bool AppBase::InitGUI()
{
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	m_guiContextCreated = true;
	ImGuiIO& io = ImGui::GetIO();
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;   // 에디터 창 도킹
	ImGui::StyleColorsLight();

	// 로그 콘솔에 한글을 표시해야 하므로 시스템의 맑은 고딕을 추가함. 없으면 기본 폰트(ASCII 만)를 씀.
	// ImGui 1.92 는 글리프를 필요할 때 만드므로 글리프 범위를 미리 지정하지 않아도 됨.
	if (GetFileAttributesW(L"C:/Windows/Fonts/malgun.ttf") != INVALID_FILE_ATTRIBUTES)
	{
		ImFontConfig fontConfig;
		fontConfig.OversampleH = 2;
		if (io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/malgun.ttf", 15.0f, &fontConfig) == nullptr)
		{
			Log::Warn("맑은 고딕 폰트를 읽지 못해 ImGui 기본 폰트를 쓴다 (한글은 ? 로 보인다).");
		}
	}
	return true;
}
