#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace RHI
{
	class Device;
	class CommandList;
}

// 프로파일러. CPU 구간과 GPU 타임스탬프 구간.
//
// CPU: QueryPerformanceCounter 로 잰 중첩 구간. ProfileScope RAII 로 감쌈.
//      프레임마다 목록을 만들고 BeginFrame 에서 "직전 프레임" 결과로 넘김
//      (패널은 항상 완성된 프레임을 봄).
// GPU: RHI CommandList::WriteTimestamp 로 슬롯 두 개(시작·끝)를 기록하고,
//      결과는 Device 가 몇 프레임 뒤에 돌려줌 (D3D11: 쿼리 GetData, D3D12: 펜스 뒤 리드백).
//      그래서 GPU 결과는 CPU 결과보다 늦음
//      (D3D12 는 kFrameCount = 2 프레임, D3D11 은 쿼리 세트 kTimestampSets = 6 개를 돌려 써서 6 프레임).
//      어느 프레임의 결과인지는 frameNumber 로 알 수 있음.
//      슬롯 번호는 프레임 안에서 0 부터 순서대로 배정함.
//
// Log 처럼 namespace 자유 함수 + 파일 지역 상태. 스레드는 하나(렌더 스레드)라고 가정함.
namespace Profiler
{
	struct CpuSample
	{
		const char* name;
		float milliseconds;
		uint32_t depth;     // 중첩 깊이 (패널 들여쓰기)
		int32_t parent;     // 같은 목록에서 바깥 구간의 위치 (−1 = 최상위). 이름이 같은 구간을 부모로 구분함
	};

	struct GpuSample
	{
		const char* name;
		float milliseconds;
		uint32_t depth;
		int32_t parent;
		// 이 구간 안에서 커맨드 리스트에 기록한 수 (안쪽 구간 포함). ImGui 의 드로우는 세지 않음
		uint32_t draws;
		uint32_t indirectDraws;
		uint32_t pipelineSwitches;
		uint32_t barriers;
	};

	// 파이프라인 통계를 재는 패스 (RHI 의 slot 번호). 메인 뷰만 재고 서로 겹치지 않음.
	enum PipelineStatsPass : uint32_t
	{
		PipelineStats_ShadowLocal = 0,
		PipelineStats_ShadowCsm,
		PipelineStats_GBuffer,
		PipelineStats_Forward,   // 디퍼드면 포워드 패스, 포워드 경로면 장면 패스 전체
		PipelineStats_Count,
	};

	// 프레임 시작. 직전 프레임의 CPU 목록을 확정하고, Device 에서 완료된 GPU 결과를 읽음.
	void BeginFrame(RHI::Device* device);

	// CPU 구간. name 은 리터럴이어야 함 (포인터만 저장).
	void BeginCpu(const char* name);
	void EndCpu();

	// GPU 구간. 시작·끝 슬롯을 하나씩 소비함 (kMaxTimestamps / 2 구간까지).
	// 열려 있는 구간들의 끝 슬롯을 남겨 둘 수 없으면 새 구간은 건너뜀 (경고 한 번).
	// 같은 이름의 디버그 마커(CommandList::BeginEvent)는 프로파일러가 꺼져 있거나 구간을 건너뛰어도
	// 항상 열고 닫음 — 마커에는 개수 제한이 없음.
	void BeginGpu(RHI::CommandList& cmd, const char* name);
	void EndGpu(RHI::CommandList& cmd);

	const std::vector<CpuSample>& GetCpuSamples();   // 직전 프레임
	const std::vector<GpuSample>& GetGpuSamples();   // 가장 최근에 완료된 프레임
	uint64_t GetGpuFrameNumber();                    // 그 프레임 번호
	uint64_t GetCpuFrameNumber();                    // GetCpuSamples 가 담은 직전 프레임의 번호 (GPU 프레임 번호와 같은 기준)
	float GetCpuFrameMs();                           // 직전 프레임의 최상위 구간 합
	float GetGpuFrameMs();                           // GPU 최상위 구간 합
	// 직전 프레임(GetCpuSamples 와 같은 프레임)에 CPU 가 GPU·화면을 기다린 시간. GetCpuFrameMs 안에 들어 있음.
	void SetFrameWaitMs(float milliseconds);   // Engine 이 Present 뒤에 부름
	float GetCpuWaitMs();
	// 파이프라인 통계 쿼리. GPU 에 부담을 줄 수 있어 기본은 끔.
	bool IsPipelineStatsEnabled();
	void SetPipelineStatsEnabled(bool enabled);
	bool IsEnabled();
	void SetEnabled(bool enabled);
}

// RAII 구간.
class ProfileScope
{
public:
	explicit ProfileScope(const char* name) { Profiler::BeginCpu(name); }
	~ProfileScope() { Profiler::EndCpu(); }
	ProfileScope(const ProfileScope&) = delete;
	ProfileScope& operator=(const ProfileScope&) = delete;
};

// 파이프라인 통계 구간. active 가 거짓이거나 통계를 끄면 아무것도 안 함.
class PipelineStatsScope
{
public:
	PipelineStatsScope(RHI::CommandList& cmd, Profiler::PipelineStatsPass pass, bool active = true);
	~PipelineStatsScope();
	PipelineStatsScope(const PipelineStatsScope&) = delete;
	PipelineStatsScope& operator=(const PipelineStatsScope&) = delete;
private:
	RHI::CommandList* m_cmd = nullptr;   // nullptr = 재지 않음
	Profiler::PipelineStatsPass m_pass;
};

class GpuProfileScope
{
public:
	GpuProfileScope(RHI::CommandList& cmd, const char* name)
		: m_cmd(cmd)
	{
		Profiler::BeginGpu(cmd, name);
	}
	~GpuProfileScope() { Profiler::EndGpu(m_cmd); }
	GpuProfileScope(const GpuProfileScope&) = delete;
	GpuProfileScope& operator=(const GpuProfileScope&) = delete;
private:
	RHI::CommandList& m_cmd;
};
