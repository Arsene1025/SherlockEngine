#include "pch.h"
#include "Core/UsageLog.h"
#include "Core/Log.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <format>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>

#pragma comment(lib, "pdh.lib")   // 성능 카운터 (GPU Engine, GPU Process Memory — 작업 관리자의 GPU 탭과 같은 원본)

namespace
{
	constexpr double kMB = 1024.0 * 1024.0;
	constexpr double kGB = 1024.0 * 1024.0 * 1024.0;

	constexpr uint32_t kSettleFrames = 10;        // 씬 로드 직후 이만큼의 프레임도 로딩으로 봄 (텍스처 업로드, PSO 생성 등)
	constexpr float kHitchMs = 50.0f;             // 끊김: 이 시간을 넘고
	constexpr float kHitchRatio = 3.0f;           //       최근 평균의 이 배수 이상인 프레임
	constexpr uint32_t kHitchLinesPerInterval = 5;   // 한 주기에 쓰는 끊김 줄 수. 넘으면 횟수만 셈

	uint64_t ToU64(const FILETIME& t)
	{
		return (static_cast<uint64_t>(t.dwHighDateTime) << 32) | t.dwLowDateTime;
	}

	double Seconds()
	{
		LARGE_INTEGER frequency, now;
		::QueryPerformanceFrequency(&frequency);
		::QueryPerformanceCounter(&now);
		return static_cast<double>(now.QuadPart) / static_cast<double>(frequency.QuadPart);
	}

	// 값이 없으면(카운터를 못 읽음) 음수. 요약의 평균·최대에서도 빠짐.
	struct Stat
	{
		double sum = 0.0;
		double peak = 0.0;
		uint32_t count = 0;

		void Add(double value)
		{
			if (value < 0.0) return;
			sum += value;
			peak = (std::max)(peak, value);
			++count;
		}
		double Average() const { return count > 0 ? sum / count : 0.0; }
	};

	// 프레임 시간 분포. 오래 실행해도 메모리가 늘지 않게 약 1% 간격의 칸에 개수와 합만 모음.
	class FrameTimes
	{
	public:
		void Add(double ms)
		{
			const double position = std::log2((std::max)(ms, kMinMs) / kMinMs) * kBinsPerOctave;
			Bin& bin = m_bins[(std::min)(static_cast<size_t>(position), m_bins.size() - 1)];
			++bin.count;
			bin.sum += ms;
			++m_count;
			m_sum += ms;
			m_worst = (std::max)(m_worst, ms);
		}

		uint64_t Count() const { return m_count; }
		double Seconds() const { return m_sum / 1000.0; }
		double Worst() const { return m_worst; }
		double AverageFps() const { return m_sum > 0.0 ? m_count * 1000.0 / m_sum : 0.0; }

		// 가장 느린 1% 프레임(적어도 한 프레임)의 평균 시간을 FPS 로 바꾼 값
		double OnePercentLowFps() const
		{
			const uint64_t wanted = (std::max)(m_count / 100, uint64_t{ 1 });
			uint64_t left = wanted;
			double sum = 0.0;
			for (size_t i = m_bins.size(); i-- > 0 && left > 0;)
			{
				const Bin& bin = m_bins[i];
				if (bin.count == 0) continue;
				const uint64_t take = (std::min)(left, bin.count);
				sum += bin.sum / static_cast<double>(bin.count) * static_cast<double>(take);
				left -= take;
			}
			return sum > 0.0 ? static_cast<double>(wanted) * 1000.0 / sum : 0.0;
		}

	private:
		static constexpr double kMinMs = 0.01;
		static constexpr double kBinsPerOctave = 64.0;
		struct Bin
		{
			uint64_t count = 0;
			double sum = 0.0;
		};
		std::array<Bin, 64 * 24> m_bins{};   // 0.01 ms ~ 약 168초
		uint64_t m_count = 0;
		double m_sum = 0.0;
		double m_worst = 0.0;
	};

	// GPU 카운터. 인스턴스 이름은 "pid_1234_luid_0x…_0x…_phys_0_eng_0_engtype_3D" 꼴이고, 프로세스·어댑터·엔진마다 하나씩 있음.
	class GpuCounters
	{
	public:
		struct Sample
		{
			double gamePercent = -1.0;    // 이 게임. 가장 바쁜 엔진(보통 3D)의 값 — 작업 관리자의 프로세스별 GPU 와 같은 방식
			double totalPercent = -1.0;   // 모든 프로세스. 같은 엔진끼리 더한 뒤 가장 바쁜 엔진
			double gameMB = -1.0;         // 이 게임의 전용 GPU 메모리
			double totalMB = -1.0;        // 그 어댑터에서 모든 프로세스가 쓰는 전용 GPU 메모리
		};

		bool Open()
		{
			if (::PdhOpenQueryW(nullptr, 0, &m_query) != ERROR_SUCCESS)
			{
				m_query = nullptr;
				return false;
			}
			// English: 카운터 이름이 Windows 표시 언어에 따라 바뀌므로 영어 이름으로 찾는 함수를 씀
			const bool engine = ::PdhAddEnglishCounterW(m_query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &m_engine) == ERROR_SUCCESS;
			if (!engine) m_engine = nullptr;
			if (::PdhAddEnglishCounterW(m_query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &m_processMemory) != ERROR_SUCCESS) m_processMemory = nullptr;
			if (::PdhAddEnglishCounterW(m_query, L"\\GPU Adapter Memory(*)\\Dedicated Usage", 0, &m_adapterMemory) != ERROR_SUCCESS) m_adapterMemory = nullptr;
			m_pidPrefix = L"pid_" + std::to_wstring(::GetCurrentProcessId()) + L"_";
			::PdhCollectQueryData(m_query);   // 사용률은 두 번 읽은 값의 차이라서 기준값을 먼저 읽어 둠
			return engine;
		}

		void Close()
		{
			if (m_query != nullptr)
			{
				::PdhCloseQuery(m_query);
				m_query = nullptr;
			}
		}

		Sample Read()
		{
			Sample result;
			if (m_query == nullptr || ::PdhCollectQueryData(m_query) != ERROR_SUCCESS) return result;

			std::map<std::wstring, double> gameEngines, allEngines;
			if (ForEach(m_engine, [&](const std::wstring& name, double value)
				{
					const size_t luid = name.find(L"luid_");
					if (luid == std::wstring::npos) return;
					const std::wstring engine = name.substr(luid);
					allEngines[engine] += value;
					if (name.starts_with(m_pidPrefix)) gameEngines[engine] += value;
				}))
			{
				result.gamePercent = Largest(gameEngines);
				result.totalPercent = Largest(allEngines);
			}

			std::wstring adapter;   // 이 게임이 메모리를 가장 많이 쓰는 어댑터 (내장·외장 GPU 가 같이 있는 노트북)
			ForEach(m_processMemory, [&](const std::wstring& name, double value)
			{
				if (!name.starts_with(m_pidPrefix) || value / kMB <= result.gameMB) return;
				result.gameMB = value / kMB;
				adapter = name.substr(m_pidPrefix.size());
			});
			ForEach(m_adapterMemory, [&](const std::wstring& name, double value)
			{
				if (!adapter.empty() && name.starts_with(adapter)) result.totalMB = (std::max)(result.totalMB, value / kMB);
			});
			return result;
		}

	private:
		static double Largest(const std::map<std::wstring, double>& values)
		{
			double largest = 0.0;
			for (const auto& [name, value] : values) largest = (std::max)(largest, value);
			return (std::min)(largest, 100.0);   // 표본 시각의 오차로 100 을 조금 넘을 수 있음
		}

		template <typename Visit>
		bool ForEach(PDH_HCOUNTER counter, Visit&& visit)
		{
			if (counter == nullptr) return false;
			DWORD bytes = 0, count = 0;
			if (::PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA)) return false;
			m_buffer.resize(bytes);
			auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(m_buffer.data());
			if (::PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS) return false;
			for (DWORD i = 0; i < count; ++i)
			{
				const DWORD status = items[i].FmtValue.CStatus;
				if (status != PDH_CSTATUS_VALID_DATA && status != PDH_CSTATUS_NEW_DATA) continue;   // 방금 생긴 인스턴스는 차이를 낼 기준값이 없음
				visit(std::wstring(items[i].szName), items[i].FmtValue.doubleValue);
			}
			return true;
		}

		PDH_HQUERY m_query = nullptr;
		PDH_HCOUNTER m_engine = nullptr;
		PDH_HCOUNTER m_processMemory = nullptr;
		PDH_HCOUNTER m_adapterMemory = nullptr;
		std::wstring m_pidPrefix;
		std::vector<uint8_t> m_buffer;
	};

	// CPU. 두 번 읽은 누적 시간의 차이로 계산함.
	struct CpuTimes
	{
		uint64_t process = 0;      // 이 게임 (커널 + 사용자, 100 ns)
		uint64_t systemBusy = 0;   // PC 전체에서 일한 시간
		uint64_t systemAll = 0;    // PC 전체 (논리 코어 수 × 흐른 시간)

		static CpuTimes Read()
		{
			CpuTimes times;
			FILETIME creation, exit, kernel, user, idle;
			if (::GetProcessTimes(::GetCurrentProcess(), &creation, &exit, &kernel, &user)) times.process = ToU64(kernel) + ToU64(user);
			if (::GetSystemTimes(&idle, &kernel, &user))
			{
				times.systemAll = ToU64(kernel) + ToU64(user);   // 커널 시간에 유휴 시간이 들어 있음
				times.systemBusy = times.systemAll - ToU64(idle);
			}
			return times;
		}
	};

	struct State
	{
		std::thread thread;
		std::mutex mutex;
		std::condition_variable wake;
		bool stop = false;
		bool running = false;   // 메인 스레드만 읽고 씀
		float interval = 5.0f;

		// 메인 스레드 → 측정 스레드 (mutex 로 보호)
		std::vector<float> frames;       // 지난 주기 뒤의 플레이 프레임 시간(ms). 로딩은 빠져 있음
		uint32_t intervalHitches = 0;
		uint32_t hitches = 0;
		uint32_t loads = 0;
		double longestLoadMs = 0.0;

		// 메인 스레드만
		double lastFrame = 0.0;          // 0 = 다음 프레임은 시간을 재지 않음
		float recentMs = 0.0f;           // 최근 프레임 시간의 이동 평균 (끊김 판단의 기준). 0 = 아직 없음
		std::string scene = "-";
		uint32_t loadDepth = 0;
		uint32_t settleFrames = 0;       // 0 보다 크면 로딩 직후. 프레임마다 1씩 줄어듦
		double loadBegin = 0.0;          // 0 = 로딩 중이 아님
		double loadReadSeconds = 0.0;    // 그중 씬을 읽은 시간
	};

	// 일부러 해제하지 않음: Stop 없이 프로세스가 끝나는 경로에서 전역 std::thread 의 소멸자가 terminate 를 부르지 않게 함.
	State& S()
	{
		static State* state = new State;
		return *state;
	}

	std::string Number(double value, const char* unit)
	{
		return value < 0.0 ? std::string("-") : std::format("{:.0f}{}", value, unit);
	}

	// 메인 스레드. 로딩 한 번을 로그에 쓰고 요약에 더함.
	void FinishLoading(State& s, double now)
	{
		const double totalMs = (now - s.loadBegin) * 1000.0;
		const double readMs = s.loadReadSeconds * 1000.0;
		s.loadBegin = 0.0;
		s.loadReadSeconds = 0.0;
		s.settleFrames = 0;
		{
			std::lock_guard<std::mutex> lock(s.mutex);
			++s.loads;
			s.longestLoadMs = (std::max)(s.longestLoadMs, totalMs);
		}
		Log::Info("로딩: %s, %.0f ms (씬 읽기 %.0f ms, 시작 처리와 첫 프레임들 %.0f ms) — FPS 통계에서 뺌", s.scene.c_str(), totalMs, readMs, totalMs - readMs);
	}

	void LogMachine()
	{
		wchar_t name[128] = L"?";
		DWORD bytes = sizeof(name);
		::RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, name, &bytes);
		MEMORYSTATUSEX memory = { sizeof(memory) };
		::GlobalMemoryStatusEx(&memory);
		Log::Info("PC 사양: CPU %s (논리 코어 %lu개), RAM %.1f GB", Log::ToUtf8(name).c_str(), ::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), static_cast<double>(memory.ullTotalPhys) / kGB);
	}

	void Run()
	{
		State& s = S();
		::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		GpuCounters gpu;
		if (!gpu.Open())
		{
			Log::Warn("사용량: GPU 카운터를 열지 못해 GPU 값은 '-' 로 남김");
		}
		const double cores = (std::max)(1.0, static_cast<double>(::GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)));
		const double begin = Seconds();
		double lastTime = begin;
		CpuTimes lastCpu = CpuTimes::Read();

		Stat cpuGame, cpuTotal, gpuGame, gpuTotal, ram, vram;
		FrameTimes allFrames;
		std::vector<float> frames;
		for (;;)
		{
			{
				std::unique_lock<std::mutex> lock(s.mutex);
				if (s.wake.wait_for(lock, std::chrono::duration<float>(s.interval), [&] { return s.stop; })) break;
			}
			const GpuCounters::Sample g = gpu.Read();
			const double now = Seconds();
			const double elapsed = now - lastTime;
			const CpuTimes cpu = CpuTimes::Read();
			if (elapsed <= 0.0) continue;

			uint32_t hitches = 0;
			frames.clear();
			{
				std::lock_guard<std::mutex> lock(s.mutex);
				frames.swap(s.frames);
				hitches = std::exchange(s.intervalHitches, 0);
			}
			FrameTimes intervalFrames;
			for (const float ms : frames)
			{
				intervalFrames.Add(ms);
				allFrames.Add(ms);
			}
			const std::string fpsText = intervalFrames.Count() > 0
				? std::format("FPS {:.0f} (1% low {:.0f}, 최장 프레임 {:.0f} ms, 끊김 {}회)", intervalFrames.AverageFps(), intervalFrames.OnePercentLowFps(), intervalFrames.Worst(), hitches)
				: std::string("FPS - (플레이 프레임 없음)");

			const double usedCores = static_cast<double>(cpu.process - lastCpu.process) * 1e-7 / elapsed;
			const uint64_t all = cpu.systemAll - lastCpu.systemAll;
			const double cpuGamePercent = usedCores / cores * 100.0;
			const double cpuTotalPercent = all > 0 ? static_cast<double>(cpu.systemBusy - lastCpu.systemBusy) / static_cast<double>(all) * 100.0 : 0.0;
			lastTime = now;
			lastCpu = cpu;

			PROCESS_MEMORY_COUNTERS_EX process = { sizeof(process) };
			::GetProcessMemoryInfo(::GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), sizeof(process));
			MEMORYSTATUSEX memory = { sizeof(memory) };
			::GlobalMemoryStatusEx(&memory);
			const double ramMB = static_cast<double>(process.WorkingSetSize) / kMB;

			const std::string line = std::format(
				"사용량: {} | CPU {:.1f}% (코어 {:.2f}개분, PC 전체 {:.0f}%) | GPU {} (PC 전체 {}) | RAM {:.0f} MB (커밋 {:.0f} MB, PC 전체 {:.1f}/{:.1f} GB) | VRAM {} (PC 전체 {})",
				fpsText, cpuGamePercent, usedCores, cpuTotalPercent, Number(g.gamePercent, "%"), Number(g.totalPercent, "%"), ramMB, static_cast<double>(process.PrivateUsage) / kMB,
				static_cast<double>(memory.ullTotalPhys - memory.ullAvailPhys) / kGB, static_cast<double>(memory.ullTotalPhys) / kGB, Number(g.gameMB, " MB"), Number(g.totalMB, " MB"));
			Log::Info("%s", line.c_str());

			cpuGame.Add(cpuGamePercent);
			cpuTotal.Add(cpuTotalPercent);
			gpuGame.Add(g.gamePercent);
			gpuTotal.Add(g.totalPercent);
			ram.Add(ramMB);
			vram.Add(g.gameMB);
		}
		gpu.Close();

		// 마지막 주기를 채우지 못한 프레임도 요약에 넣음. Stop 이 이 스레드를 기다리는 중이라 새로 들어오는 값은 없음.
		uint32_t hitches = 0, loads = 0;
		double longestLoadMs = 0.0;
		{
			std::lock_guard<std::mutex> lock(s.mutex);
			for (const float ms : s.frames) allFrames.Add(ms);
			s.frames.clear();
			hitches = s.hitches;
			loads = s.loads;
			longestLoadMs = s.longestLoadMs;
		}
		if (allFrames.Count() > 0 || cpuGame.count > 0)
		{
			const std::string fpsText = allFrames.Count() > 0
				? std::format("FPS 평균 {:.0f}, 1% low {:.0f} | 끊김 {}회 (최장 프레임 {:.0f} ms, 플레이 {:.0f}초)", allFrames.AverageFps(), allFrames.OnePercentLowFps(), hitches, allFrames.Worst(), allFrames.Seconds())
				: std::string("FPS - (플레이 프레임 없음)");
			const std::string loadText = loads > 0 ? std::format("로딩 {}회 (최장 {:.0f} ms)", loads, longestLoadMs) : std::string("로딩 0회");
			const std::string cpuText = cpuGame.count > 0 ? std::format("{:.1f}/{:.1f}%", cpuGame.Average(), cpuGame.peak) : std::string("-");
			const auto averagePeak = [](const Stat& stat, const char* unit)
			{
				return stat.count > 0 ? std::format("{:.0f}/{:.0f}{}", stat.Average(), stat.peak, unit) : std::string("-");
			};
			const std::string line = std::format(
				"사용량 요약 ({:.0f}초, {}회, 점유율은 평균/최대): {} | {} | CPU {} (PC 전체 {}) | GPU {} (PC 전체 {}) | RAM {} | VRAM {}",
				Seconds() - begin, cpuGame.count, fpsText, loadText, cpuText, averagePeak(cpuTotal, "%"), averagePeak(gpuGame, "%"), averagePeak(gpuTotal, "%"),
				averagePeak(ram, " MB"), averagePeak(vram, " MB"));
			Log::Info("%s", line.c_str());
		}
	}
}

namespace UsageLog
{
	void Start(float intervalSeconds)
	{
		State& s = S();
		if (s.running || !(intervalSeconds > 0.0f)) return;
		s.interval = (std::max)(intervalSeconds, 0.5f);
		s.stop = false;
		s.running = true;
		s.lastFrame = 0.0;
		s.recentMs = 0.0f;
		s.frames.clear();
		s.intervalHitches = s.hitches = s.loads = 0;
		s.longestLoadMs = 0.0;
		LogMachine();
		s.thread = std::thread(Run);
	}

	void OnFrame()
	{
		State& s = S();
		if (!s.running) return;
		const double now = Seconds();
		const float ms = s.lastFrame > 0.0 ? static_cast<float>((now - s.lastFrame) * 1000.0) : 0.0f;
		s.lastFrame = now;

		if (s.settleFrames > 0)
		{
			// 로딩 직후의 프레임은 들쭉날쭉하므로 가장 짧은 것을 끊김 판단의 첫 기준으로 삼음
			if (ms > 0.0f) s.recentMs = s.recentMs > 0.0f ? (std::min)(s.recentMs, ms) : ms;
			if (--s.settleFrames == 0) FinishLoading(s, now);
			return;
		}
		if (ms <= 0.0f) return;

		const float usualMs = s.recentMs > 0.0f ? s.recentMs : ms;
		const bool hitch = ms > kHitchMs && ms >= usualMs * kHitchRatio;
		// 한 번 튄 값이 기준을 크게 올리지 않게 자름. 계속 느리면 십여 프레임 안에 기준이 따라가 끊김으로 세지 않음
		s.recentMs = usualMs + ((std::min)(ms, usualMs * kHitchRatio) - usualMs) * 0.1f;

		bool writeLine = false;
		{
			std::lock_guard<std::mutex> lock(s.mutex);
			s.frames.push_back(ms);
			if (hitch)
			{
				++s.hitches;
				writeLine = ++s.intervalHitches <= kHitchLinesPerInterval;
			}
		}
		if (writeLine)
		{
			Log::Info("끊김: %.0f ms (직전 평균 %.1f ms, 씬 %s)", ms, usualMs, s.scene.c_str());
		}
	}

	void SkipFrame()
	{
		S().lastFrame = 0.0;
	}

	void Stop()
	{
		State& s = S();
		if (!s.running) return;
		if (s.loadBegin > 0.0) FinishLoading(s, Seconds());   // 로딩 직후에 끝낸 경우
		{
			std::lock_guard<std::mutex> lock(s.mutex);
			s.stop = true;
		}
		s.wake.notify_one();
		s.thread.join();
		s.running = false;
	}

	LoadingScope::LoadingScope(const char* scenePath)
	{
		State& s = S();
		if (!s.running) return;
		m_begin = Seconds();
		++s.loadDepth;
		if (s.loadBegin <= 0.0) s.loadBegin = m_begin;   // 앞 로딩의 직후 프레임 중이면 하나로 이어서 셈

		// Scenes 폴더 아래 경로만 남김
		s.scene = scenePath;
		const std::string folder = "\\Scenes\\";
		if (const size_t at = s.scene.rfind(folder); at != std::string::npos) s.scene.erase(0, at + folder.size());
	}

	LoadingScope::~LoadingScope()
	{
		State& s = S();
		if (m_begin <= 0.0 || !s.running || --s.loadDepth > 0) return;
		s.loadReadSeconds += Seconds() - m_begin;
		s.settleFrames = kSettleFrames;
		s.recentMs = 0.0f;
	}
}
