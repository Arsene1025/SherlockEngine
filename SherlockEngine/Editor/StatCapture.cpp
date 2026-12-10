#include "pch.h"
#include "Editor/StatCapture.h"
#include "Core/Log.h"
#include "Core/Paths.h"
#include "Core/Profiler.h"
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <limits>
#include <vector>

namespace
{
	// 구간 열 하나 ("깊이|이름"). name 은 복사본 — 스크립트 DLL 을 다시 올리면 리터럴 포인터가 사라지므로.
	// ptr 은 같은 리터럴을 빨리 찾기 위한 단서일 뿐이고, 맞아도 문자열을 다시 비교함.
	struct Column
	{
		std::string name;
		uint32_t depth = 0;
		const char* ptr = nullptr;
	};

	struct FrameRow
	{
		uint64_t frame = 0;
		double timeSec = 0.0;   // 기록 시작부터 dt 누적
		float cpuMs = 0.0f;     // Profiler 최상위 구간 합
		uint32_t sceneIndex = 0;
		StatCapture::FrameInput input;
		std::vector<float> sections;   // 그 프레임까지 알려진 열 수만큼 (뒤에 생긴 열은 빈칸). 없는 구간은 NaN
	};

	struct GpuRow
	{
		uint64_t frame = 0;
		float gpuMs = 0.0f;
		std::vector<float> sections;
	};

	struct State
	{
		bool armed = false;
		bool recording = false;
		bool profilerWasEnabled = true;
		std::wstring lastOutputDir;

		std::string sceneName;
		std::string backend;
		std::string startTime;
		std::vector<std::pair<uint64_t, std::string>> scenes;   // (시작 프레임, 이름). sceneIndex 가 가리킴
		double timeSec = 0.0;
		uint64_t lastGpuFrame = UINT64_MAX;

		std::vector<Column> cpuColumns, gpuColumns;
		std::vector<FrameRow> frames;
		std::vector<GpuRow> gpuRows;
	};

	State& S()
	{
		static State state;
		return state;
	}

	constexpr float kMissing = std::numeric_limits<float>::quiet_NaN();

	uint32_t FindColumn(std::vector<Column>& columns, const char* name, uint32_t depth)
	{
		const char* safe = name != nullptr ? name : "(null)";
		for (uint32_t i = 0; i < columns.size(); ++i)
		{
			if (columns[i].ptr == safe && columns[i].depth == depth && columns[i].name == safe) return i;
		}
		for (uint32_t i = 0; i < columns.size(); ++i)
		{
			if (columns[i].depth == depth && columns[i].name == safe)
			{
				columns[i].ptr = safe;
				return i;
			}
		}
		columns.push_back(Column{ safe, depth, safe });
		return static_cast<uint32_t>(columns.size() - 1);
	}

	template <typename Sample>
	void AddSections(std::vector<Column>& columns, std::vector<float>& out, const std::vector<Sample>& samples)
	{
		for (const Sample& sample : samples)
		{
			const uint32_t column = FindColumn(columns, sample.name, sample.depth);
			if (out.size() <= column)
			{
				out.resize(column + 1, kMissing);
			}
			out[column] = std::isnan(out[column]) ? sample.milliseconds : out[column] + sample.milliseconds;   // 같은 이름이 여러 번이면 더함
		}
	}

	std::string LocalTimeString(const char* format)
	{
		const std::time_t now = std::time(nullptr);
		std::tm local = {};
		localtime_s(&local, &now);
		char buffer[64] = {};
		std::strftime(buffer, sizeof(buffer), format, &local);
		return buffer;
	}

	std::wstring Widen(const std::string& utf8)
	{
		if (utf8.empty()) return std::wstring();
		const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
		std::wstring wide(static_cast<size_t>(length), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), length);
		return wide;
	}

	std::wstring SanitizeForPath(const std::string& utf8)
	{
		std::wstring name = Widen(utf8);
		for (wchar_t& c : name)
		{
			if (c < 32 || wcschr(L"<>:\"/\\|?*", c) != nullptr) c = L'_';
		}
		return name.empty() ? L"Scene" : name;
	}

	std::wstring OutputRoot()
	{
		if (Paths::HasEngineSourceTree())
		{
			return Paths::GetEngineRoot() + L"..\\logs\\stat-capture\\";
		}
		return Paths::GetExecutableDir() + L"stat-capture\\";
	}

	// CSV 필드: 쉼표·따옴표가 있으면 따옴표로 감쌈.
	void WriteField(FILE* f, const std::string& text)
	{
		if (text.find_first_of(",\"\n") == std::string::npos)
		{
			fputs(text.c_str(), f);
			return;
		}
		fputc('"', f);
		for (char c : text)
		{
			if (c == '"') fputc('"', f);
			fputc(c, f);
		}
		fputc('"', f);
	}

	void WriteSectionHeader(FILE* f, const std::vector<Column>& columns)
	{
		for (const Column& column : columns)
		{
			fputc(',', f);
			WriteField(f, std::to_string(column.depth) + "|" + column.name);
		}
		fputc('\n', f);
	}

	void WriteSections(FILE* f, const std::vector<float>& sections, size_t columnCount)
	{
		for (size_t i = 0; i < columnCount; ++i)
		{
			if (i < sections.size() && !std::isnan(sections[i]))
			{
				fprintf(f, ",%.4f", sections[i]);
			}
			else
			{
				fputc(',', f);
			}
		}
		fputc('\n', f);
	}

	FILE* OpenUtf8(const std::wstring& path)
	{
		FILE* f = nullptr;
		if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || f == nullptr)
		{
			Log::Error("Stat 기록: 파일을 열 수 없음 (%s)", Log::ToUtf8(path.c_str()).c_str());
			return nullptr;
		}
		fputs("\xEF\xBB\xBF", f);   // BOM (엑셀이 한글 구간 이름을 UTF-8 로 읽게)
		return f;
	}
}

namespace StatCapture
{
	bool IsArmed()
	{
		return S().armed;
	}

	void SetArmed(bool armed)
	{
		S().armed = armed;
	}

	bool IsRecording()
	{
		return S().recording;
	}

	size_t GetFrameCount()
	{
		return S().frames.size();
	}

	const std::wstring& GetLastOutputDir()
	{
		return S().lastOutputDir;
	}

	void Begin(const std::string& sceneName, const char* backend)
	{
		State& s = S();
		if (s.recording) return;
		s.recording = true;
		s.sceneName = sceneName;
		s.backend = backend != nullptr ? backend : "";
		s.startTime = LocalTimeString("%Y-%m-%d %H:%M:%S");
		s.scenes.clear();
		s.scenes.emplace_back(0, sceneName);
		s.timeSec = 0.0;
		s.lastGpuFrame = Profiler::GetGpuFrameNumber();   // 재생 전에 도착한 결과는 넣지 않음
		s.cpuColumns.clear();
		s.gpuColumns.clear();
		s.frames.clear();
		s.gpuRows.clear();
		s.frames.reserve(60 * 60 * 10);   // 144 fps 로 5 분 남짓. 넘으면 늘어날 뿐
		s.gpuRows.reserve(60 * 60 * 10);
		s.profilerWasEnabled = Profiler::IsEnabled();
		Profiler::SetEnabled(true);
		Log::Info("Stat 기록 시작: %s (%s)", sceneName.c_str(), s.backend.c_str());
	}

	void MarkScene(const std::string& sceneName)
	{
		State& s = S();
		if (!s.recording) return;
		const uint64_t frame = s.frames.empty() ? 0 : s.frames.back().frame + 1;
		s.scenes.emplace_back(frame, sceneName);
	}

	void Sample(const FrameInput& input)
	{
		State& s = S();
		if (!s.recording) return;

		FrameRow row;
		row.frame = Profiler::GetCpuFrameNumber();
		s.timeSec += input.rawDtMs / 1000.0;
		row.timeSec = s.timeSec;
		row.cpuMs = Profiler::GetCpuFrameMs();
		row.sceneIndex = static_cast<uint32_t>(s.scenes.size() - 1);
		row.input = input;
		AddSections(s.cpuColumns, row.sections, Profiler::GetCpuSamples());
		s.frames.push_back(std::move(row));

		const uint64_t gpuFrame = Profiler::GetGpuFrameNumber();
		if (gpuFrame != s.lastGpuFrame)
		{
			s.lastGpuFrame = gpuFrame;
			GpuRow gpu;
			gpu.frame = gpuFrame;
			gpu.gpuMs = Profiler::GetGpuFrameMs();
			AddSections(s.gpuColumns, gpu.sections, Profiler::GetGpuSamples());
			s.gpuRows.push_back(std::move(gpu));
		}
	}

	void End()
	{
		State& s = S();
		if (!s.recording) return;
		s.recording = false;
		Profiler::SetEnabled(s.profilerWasEnabled);

		if (s.frames.empty())
		{
			Log::Info("Stat 기록: 기록한 프레임이 없어 파일을 쓰지 않음");
			return;
		}

		const std::wstring dir = OutputRoot() + SanitizeForPath(s.sceneName) + L"_" + Widen(LocalTimeString("%Y%m%d-%H%M%S")) + L"\\";
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		if (ec)
		{
			Log::Error("Stat 기록: 폴더를 만들 수 없음 (%s) %s", Log::ToUtf8(dir.c_str()).c_str(), ec.message().c_str());
			return;
		}

		if (FILE* f = OpenUtf8(dir + L"meta.txt"))
		{
			fprintf(f, "scene=%s\n", s.sceneName.c_str());
			fprintf(f, "backend=%s\n", s.backend.c_str());
#ifdef _DEBUG
			fputs("config=Debug\n", f);
#else
			fputs("config=Release\n", f);
#endif
			fputs("host=editor\n", f);
			fprintf(f, "start=%s\n", s.startTime.c_str());
			fprintf(f, "end=%s\n", LocalTimeString("%Y-%m-%d %H:%M:%S").c_str());
			fprintf(f, "frames=%zu\n", s.frames.size());
			fprintf(f, "gpu_rows=%zu\n", s.gpuRows.size());
			fprintf(f, "duration_s=%.3f\n", s.timeSec);
			for (size_t i = 0; i < s.scenes.size(); ++i)
			{
				fprintf(f, "scene_%zu=%llu,%s\n", i, static_cast<unsigned long long>(s.scenes[i].first), s.scenes[i].second.c_str());
			}
			fclose(f);
		}

		if (FILE* f = OpenUtf8(dir + L"frames.csv"))
		{
			fputs("frame,t_s,scene,state,vsync,dt_ms,cpu_ms,view_w,view_h,objects,draws,shadow_draws,shadow_views,triangles,draw_items,culled,shadow_culled,pso_switches,instanced_batches,particle_emitters,particles_spawned,particle_emitters_idle,trails", f);   // trails 가 마지막 고정 열 (stat_report.py 가 그 뒤를 구간 열로 읽음)
			WriteSectionHeader(f, s.cpuColumns);
			for (const FrameRow& r : s.frames)
			{
				const FrameInput& in = r.input;
				fprintf(f, "%llu,%.4f,%u,%c,%d,%.4f,%.4f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u",
					static_cast<unsigned long long>(r.frame), r.timeSec, r.sceneIndex, in.state, in.vsync ? 1 : 0, in.rawDtMs, r.cpuMs,
					in.viewWidth, in.viewHeight, in.objects, in.draws, in.shadowDraws, in.shadowViews, in.triangles, in.drawItems,
					in.culled, in.shadowCulled, in.pipelineSwitches, in.instancedBatches, in.particleEmitters, in.particlesSpawned, in.particleEmittersIdle, in.trails);
				WriteSections(f, r.sections, s.cpuColumns.size());
			}
			fclose(f);
		}

		if (FILE* f = OpenUtf8(dir + L"gpu.csv"))
		{
			fputs("frame,gpu_ms", f);
			WriteSectionHeader(f, s.gpuColumns);
			for (const GpuRow& r : s.gpuRows)
			{
				fprintf(f, "%llu,%.4f", static_cast<unsigned long long>(r.frame), r.gpuMs);
				WriteSections(f, r.sections, s.gpuColumns.size());
			}
			fclose(f);
		}

		s.lastOutputDir = dir;
		Log::Info("Stat 기록 저장: %zu 프레임, %.1f 초 → %s", s.frames.size(), s.timeSec, Log::ToUtf8(dir.c_str()).c_str());
		s.frames.clear();
		s.frames.shrink_to_fit();
		s.gpuRows.clear();
		s.gpuRows.shrink_to_fit();
	}
}
