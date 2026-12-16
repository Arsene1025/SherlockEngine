#pragma once
#include <cstdint>
#include <string>

// 재생 중 stat 기록기.
// 에디터 ▶ 동안 프레임마다 시간·Profiler 구간·렌더 통계를 메모리에 모았다가 Stop(또는 에디터 종료)에서 CSV 로 씀.
// 프레임 중에는 파일을 쓰지 않음 (기록이 측정값을 흔들지 않게).
//
// 켜는 법: Stats 패널의 "Record stats during Play" 체크,
//         또는 실행 인자 --stat-capture=1 (EditorApp::OnInitialize 가 읽음).
// 출력: <저장소>\logs\stat-capture\<씬>_<날짜-시각>\ (엔진 소스 트리가 없으면 exe\stat-capture\)
//   meta.txt    씬·백엔드·구성·시작 시각·씬 교체 기록
//   frames.csv  CPU 프레임마다 한 줄: 실제 프레임 간격(dt), Profiler CPU 합, 상태, 렌더 통계, CPU 구간별 ms
//   gpu.csv     GPU 결과가 새로 도착할 때마다 한 줄 (D3D11 은 몇 프레임 늦음): GPU 프레임 번호, GPU 합, GPU 구간별 ms
// 두 파일의 frame 열은 같은 번호 기준이라 이어 붙일 수 있음. 결과가 오지 않은 GPU 프레임은 줄이 없음 (0 이 아님).
// 같은 구간 이름이 한 프레임에 여러 번 나오면 더함. 열 이름은 "깊이|이름".
//
// 렌더 통계는 OnUpdate 시점의 값이라 직전 프레임의 Render 결과 — CPU 구간·dt 와 같은 프레임임.
// Profiler 는 기록하는 동안 켜 두고 끝나면 원래대로 돌림.

namespace StatCapture
{
	// 한 프레임 입력. stats 는 Renderer::Stats 의 필요한 값만 (헤더가 Renderer.h 를 끌어오지 않게).
	struct FrameInput
	{
		char state = 'P';             // P 재생, Z 일시정지(에디터)
		bool vsync = false;
		float rawDtMs = 0.0f;         // Time::GetRawDeltaTime — 직전 프레임 전체 (Present·대기 포함)
		uint32_t viewWidth = 0, viewHeight = 0;
		uint32_t objects = 0;
		uint32_t draws = 0, shadowDraws = 0, shadowViews = 0, triangles = 0, drawItems = 0;
		uint32_t culled = 0, shadowCulled = 0, pipelineSwitches = 0, instancedBatches = 0;
		uint32_t particleEmitters = 0, particlesSpawned = 0, trails = 0;
		uint32_t particleEmittersIdle = 0;   // 입자가 없어 건너뛴 이미터 (docs/features/vfx-gpu-particles/particle-idle-skip-plan.html). particleEmitters 는 시뮬레이션한 수
	};

	bool IsArmed();
	void SetArmed(bool armed);
	bool IsRecording();
	size_t GetFrameCount();                 // 이번 기록의 프레임 수
	const std::wstring& GetLastOutputDir();   // 마지막으로 쓴 폴더 (없으면 빈 문자열)

	void Begin(const std::string& sceneName, const char* backend);
	void MarkScene(const std::string& sceneName);   // 재생 중 씬 교체
	void Sample(const FrameInput& input);           // OnUpdate 에서 프레임마다 (Profiler::BeginFrame 뒤)
	void End();                                     // 파일을 쓰고 기록을 닫음. 기록 중이 아니면 아무것도 안 함
}
