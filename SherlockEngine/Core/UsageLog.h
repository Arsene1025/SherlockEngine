#pragma once

// 사용량 로그: FPS, CPU, GPU, RAM, VRAM 을 몇 초마다 한 줄씩 로그에 남김. 패키징한 게임을 다른 PC 에서 돌린 뒤
// 로그 파일만 보고 점유율을 알 수 있게 하기 위함. 게임(GameApp)만 켜고, 에디터는 Stats 패널과 stat 기록이 있어 켜지 않음.
//
// 측정은 전용 스레드가 함. GPU 카운터(PDH)를 읽는 데 수 ms 가 걸릴 수 있어 메인 스레드에서 읽으면 프레임이 끊김.
// 메인 스레드는 OnFrame 으로 프레임 시간을 넘기고, 끊긴 프레임과 로딩은 그 자리에서 바로 로그에 씀 (줄의 시각 = 일어난 시각).
//
// 로딩(씬 로드 + 직후 몇 프레임)은 FPS·1% low·최장 프레임·끊김에서 빼고 따로 셈. CPU·GPU·메모리 값에는 로딩 구간도 들어 있음.
//   1% low  가장 느린 1% 프레임의 평균 시간을 FPS 로 바꾼 값
//   끊김    50 ms 를 넘고 최근 평균의 3배 이상인 프레임
// 주기는 engine.ini 의 [log] usageInterval (초, 0 = 끔).
namespace UsageLog
{
	void Start(float intervalSeconds);   // PC 사양 한 줄을 쓰고 측정 스레드를 시작함. 0 이하이거나 이미 시작했으면 아무것도 안 함
	void OnFrame();                      // 프레임 끝마다 (메인 스레드). 시작하지 않았으면 바로 돌아옴
	void SkipFrame();                    // 다음 OnFrame 까지의 시간을 통계에서 뺌 (창을 끄는 동안처럼 게임과 상관없이 멈춘 때)
	void Stop();                         // 스레드를 끝내고 평균·최대 요약을 씀. Log::Shutdown 전에 불러야 함

	// 씬을 읽는 동안을 로딩으로 표시함 (메인 스레드). 로딩은 소멸 뒤 몇 프레임까지 이어짐. 시작하지 않았으면 아무것도 안 함
	class LoadingScope
	{
	public:
		explicit LoadingScope(const char* scenePath);
		~LoadingScope();
		LoadingScope(const LoadingScope&) = delete;
		LoadingScope& operator=(const LoadingScope&) = delete;

	private:
		double m_begin = 0.0;   // 0 = 표시하지 않음
	};
}
