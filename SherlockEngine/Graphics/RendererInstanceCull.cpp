#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "Graphics/ShaderConstants.h"
#include "Graphics/Frustum.h"
#include "Scene/Camera.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include <algorithm>
#include <cstring>

using namespace DirectX;   // 이 파일 안에서만

// GPU 컬링 (Renderer 의 멤버 함수를 파일만 나눔).
// 계획: docs/features/rhi-features/rhi-features-plan.html 4단계, 공부 문서: docs/study/gpu-culling-study.html.
// 3단계(인스턴싱)에서 CPU 가 하던 "보이는 인스턴스만 스트림에 모으기"를
// 컴퓨트 셰이더가 함 (Shaders/InstanceCull.hlsli).
//
//   BuildInstanceCull       프레임에 한 번. 정렬된 전체 목록(컬링 전)에서 같은 키가 2 개 이상 이어지는 구간 = 배치.
//                           배치마다 스트림 구간 [streamBase, streamBase + 항목 수) 를 고정으로 줌.
//                           후보(항목마다 구·오브젝트·배치)·배치 표·평면을 올림.
//   DispatchInstanceCull    MainPass 앞 (렌더 패스 밖).
//                           리셋 CS (인자 = {indexCount, 0, startIndex, 0, streamBase}) → UAV 배리어 →
//                           컬링 CS (보이면 InstanceCount 를 원자적으로 +1, 받은 자리에 오브젝트 번호).
//                           끝나면 인자는 IndirectArgument, 스트림은 VertexBuffer 상태로 바꿈.
//   DrawItems               메인 뷰(gpuCulled)면 배치마다 DrawIndexedInstancedIndirect(args, 배치 × 20) 한 번.
//                           CPU 는 보이는 수를 모름.
//   ReadInstanceCullVerify  --verify-gpu-culling: 몇 프레임 뒤 인자를 Staging 으로 읽어
//                           배치마다 CPU 컬링 수와 비교.
//
// 범위: 메인 뷰의 G-buffer·포워드 패스만.
// 그림자 뷰·미리보기 뷰·배치가 아닌 항목(하나뿐, 블렌딩·스킨·바다·강조·디졸브)은 3단계 CPU 경로.

namespace
{
	constexpr uint32_t kInitialCullCandidates = 256;
	constexpr uint32_t kInitialCullBatches = 64;

	uint32_t GrownCapacity(uint32_t current, uint32_t needed, uint32_t minimum)
	{
		uint32_t capacity = (std::max)(current, minimum);
		while (capacity < needed)
		{
			capacity *= 2;
		}
		return capacity;
	}
}

void Renderer::DestroyInstanceCull()
{
	for (BufferHandle* buffer : { &m_cullCB, &m_cullCandidates, &m_cullBatches, &m_cullArgs, &m_cullStream })
	{
		if (buffer->IsValid())
		{
			m_device->DestroyBuffer(*buffer);
		}
		*buffer = BufferHandle{};
	}
	for (uint32_t i = 0; i < kCullReadbackSlots; ++i)
	{
		if (m_cullReadback[i].IsValid())
		{
			m_device->DestroyBuffer(m_cullReadback[i]);
		}
		m_cullReadback[i] = BufferHandle{};
		m_cullPending[i] = false;
		m_cullExpected[i].clear();
	}
	if (m_cullSet.IsValid())
	{
		m_device->DestroyResourceSet(m_cullSet);
	}
	m_cullSet = ResourceSetHandle{};
	m_cullCandidateCapacity = m_cullBatchCapacity = 0;
	m_gpuCullThisFrame = false;
}

bool Renderer::EnsureInstanceCullCapacity(uint32_t candidates, uint32_t batches)
{
	const bool verify = m_settings.verifyGpuCulling;
	const bool haveReadback = m_cullReadback[0].IsValid();
	if (m_cullSet.IsValid() && candidates <= m_cullCandidateCapacity && batches <= m_cullBatchCapacity && verify == haveReadback)
	{
		return true;
	}
	const uint32_t candidateCapacity = GrownCapacity(m_cullCandidateCapacity, candidates, kInitialCullCandidates);
	const uint32_t batchCapacity = GrownCapacity(m_cullBatchCapacity, batches, kInitialCullBatches);
	// 셋이 버퍼 핸들을 쥐므로 한 버퍼만 커져도 셋을 다시 만듦. 간단히 전부 다시 만듦 (커질 때만 — 몇 번 안 일어남).
	DestroyInstanceCull();

	m_cullCB = m_device->CreateBuffer(BufferDesc{ .size = sizeof(InstanceCullConstants), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_Constant, .debugName = "CB_InstanceCull" });
	m_cullCandidates = m_device->CreateBuffer(BufferDesc{ .size = candidateCapacity * static_cast<uint32_t>(sizeof(CullCandidate)), .usage = BufferUsage::Dynamic,
														  .bindFlags = BufferBind_ShaderResource, .stride = sizeof(CullCandidate), .debugName = "SB_CullCandidates" });
	m_cullBatches = m_device->CreateBuffer(BufferDesc{ .size = batchCapacity * static_cast<uint32_t>(sizeof(CullBatch)), .usage = BufferUsage::Dynamic,
													   .bindFlags = BufferBind_ShaderResource, .stride = sizeof(CullBatch), .debugName = "SB_CullBatches" });
	// 간접 인자: Raw (ByteAddressBuffer) + UAV + IndirectArgs.
	// D3D11 은 DRAWINDIRECT_ARGS 가 구조체 버퍼와 같이 될 수 없어 raw 여야 함.
	m_cullArgs = m_device->CreateBuffer(BufferDesc{ .size = batchCapacity * kCullArgsStride, .usage = BufferUsage::Default,
													.bindFlags = BufferBind_Raw | BufferBind_UnorderedAccess | BufferBind_IndirectArgs, .debugName = "RB_CullArgs" });
	// 스트림: 컴퓨트가 UAV 로 쓰고 IA 가 슬롯 1 정점 버퍼로 읽음 → Raw + UAV + Vertex, stride = uint
	// (D3D11 은 구조체 버퍼를 정점 버퍼로 쓸 수 없음).
	m_cullStream = m_device->CreateBuffer(BufferDesc{ .size = candidateCapacity * static_cast<uint32_t>(sizeof(uint32_t)), .usage = BufferUsage::Default,
													  .bindFlags = BufferBind_Raw | BufferBind_UnorderedAccess | BufferBind_Vertex, .stride = sizeof(uint32_t), .debugName = "VB_CullStream" });
	if (!m_cullCB.IsValid() || !m_cullCandidates.IsValid() || !m_cullBatches.IsValid() || !m_cullArgs.IsValid() || !m_cullStream.IsValid())
	{
		Log::Error("GPU 컬링 : 버퍼 생성 실패 (후보 %u, 배치 %u). CPU 컬링으로 그림.", candidateCapacity, batchCapacity);
		DestroyInstanceCull();
		return false;
	}
	m_cullSet = m_device->CreateResourceSet(ResourceSetDesc{
		.layout = m_layouts[Layout_InstanceCull],
		.bindings = { { .buffer = m_cullCB }, { .buffer = m_cullCandidates }, { .buffer = m_cullBatches }, { .buffer = m_cullArgs }, { .buffer = m_cullStream } },
		.debugName = "Set_InstanceCull",
	});
	if (!m_cullSet.IsValid())
	{
		Log::Error("GPU 컬링 : ResourceSet 생성 실패. CPU 컬링으로 그림.");
		DestroyInstanceCull();
		return false;
	}
	if (verify)
	{
		// CopyBuffer 는 크기가 같아야 하므로 인자 버퍼와 같은 크기.
		// 인자 버퍼를 키우면 같이 다시 만들고 대기 중인 리드백은 버림.
		for (uint32_t i = 0; i < kCullReadbackSlots; ++i)
		{
			m_cullReadback[i] = m_device->CreateBuffer(BufferDesc{ .size = batchCapacity * kCullArgsStride, .usage = BufferUsage::Staging, .bindFlags = 0, .debugName = "RB_CullArgsReadback" });
			if (!m_cullReadback[i].IsValid())
			{
				Log::Error("GPU 컬링 : 검증용 Staging 버퍼 생성 실패. 검증 없이 그림.");
				m_settings.verifyGpuCulling = false;
				break;
			}
		}
	}
	m_cullCandidateCapacity = candidateCapacity;
	m_cullBatchCapacity = batchCapacity;
	Log::Info("GPU 컬링 : 용량 후보 %u, 배치 %u%s", candidateCapacity, batchCapacity, m_settings.verifyGpuCulling ? " (검증 리드백 켬)" : "");
	return true;
}

void Renderer::BuildInstanceCull(const Camera& cullCamera)
{
	m_gpuCullThisFrame = false;
	m_stats.gpuCullBatches = 0;
	m_stats.gpuCullCandidates = 0;
	++m_cullFrame;
	// t21 (행렬) 이 있어야 인스턴스 VS 가 그림 — 인스턴싱이 켜져 있고 행렬 버퍼가 모든 오브젝트를 담았을 때만.
	if (!m_settings.gpuCulling || m_occlusionThisFrame || !m_settings.instancing || m_objects.size() > m_instanceCapacity)
	{
		return;
	}
	if (!GetComputePipeline(ComputePass_InstanceCullReset).IsValid() || !GetComputePipeline(ComputePass_InstanceCull).IsValid())
	{
		static bool warned = false;
		if (!warned)
		{
			Log::Error("GPU 컬링 : 컴퓨트 PSO 가 없어 CPU 컬링으로 그림.");
		}
		warned = true;
		return;
	}

	// 배치 = 정렬된 전체 목록(블렌딩 포함, 컬링 전)에서 같은 키가 2 개 이상 이어지는 구간.
	// 패스마다 컬링 결과로 나누던 3단계와 달리 프레임에 한 번 정하므로 스트림 구간을 배치마다 고정으로 줄 수 있음
	// (GPU 는 그 구간 앞쪽부터 채우고 InstanceCount 만 씀).
	m_cullRanges.clear();
	m_cullCandidateData.clear();
	m_cullBatchData.clear();
	m_itemCullBatch.assign(m_drawList.size(), -1);
	const uint32_t count = static_cast<uint32_t>(m_drawList.size());
	for (uint32_t i = 0; i < count;)
	{
		const DrawItem& first = m_drawList[i];
		uint32_t end = i + 1;
		if (first.instanceable)
		{
			while (end < count && SameInstanceKey(first, m_drawList[end]))
			{
				++end;
			}
		}
		if (end - i >= 2)
		{
			const uint32_t batch = static_cast<uint32_t>(m_cullRanges.size());
			m_cullRanges.push_back(CullBatchRange{ .firstItem = i, .itemCount = end - i });
			m_cullBatchData.push_back(CullBatch{ .indexCount = first.indexCount, .startIndex = first.indexStart, .baseVertex = 0,
												 .streamBase = static_cast<uint32_t>(m_cullCandidateData.size()) });
			for (uint32_t k = i; k < end; ++k)
			{
				m_itemCullBatch[k] = static_cast<int32_t>(batch);
				m_cullCandidateData.push_back(CullCandidate{ .sphere = m_objects[m_drawList[k].object].sphere, .object = m_drawList[k].object, .batch = batch });
			}
		}
		i = end;
	}
	if (m_cullRanges.empty())
	{
		return;   // 배치가 없으면 디스패치도 없음 (전부 CPU 경로)
	}
	const uint32_t candidateCount = static_cast<uint32_t>(m_cullCandidateData.size());
	const uint32_t batchCount = static_cast<uint32_t>(m_cullRanges.size());
	if (!EnsureInstanceCullCapacity(candidateCount, batchCount))
	{
		m_itemCullBatch.assign(m_drawList.size(), -1);
		return;
	}

	// 평면은 CPU Frustum 그대로 — 셰이더가 같은 식(Frustum::Intersects)으로 검사하므로 CPU 컬링과 결과가 맞음.
	const Frustum frustum = Frustum::FromViewProj(cullCamera.GetViewMatrix() * cullCamera.GetProjectionMatrix());
	InstanceCullConstants constants = {};
	std::memcpy(constants.planes, frustum.planes, sizeof(constants.planes));
	constants.planeCount = frustum.count;
	constants.candidateCount = candidateCount;
	constants.batchCount = batchCount;
	m_device->UpdateBuffer(m_cullCB, &constants, sizeof(constants));
	m_device->UpdateBuffer(m_cullCandidates, m_cullCandidateData.data(), candidateCount * static_cast<uint32_t>(sizeof(CullCandidate)));
	m_device->UpdateBuffer(m_cullBatches, m_cullBatchData.data(), batchCount * static_cast<uint32_t>(sizeof(CullBatch)));

	if (m_settings.verifyGpuCulling)
	{
		// 같은 평면으로 CPU 가 센 배치마다 보이는 수. 리드백이 몇 프레임 뒤에 오므로 복사할 때 슬롯에 같이 넣어 둠.
		m_cullExpectedScratch.assign(batchCount, 0);
		for (const CullCandidate& c : m_cullCandidateData)
		{
			if (frustum.Intersects(c.sphere))
			{
				++m_cullExpectedScratch[c.batch];
			}
		}
	}
	m_stats.gpuCullBatches = batchCount;
	m_stats.gpuCullCandidates = candidateCount;
	m_gpuCullThisFrame = true;
}

void Renderer::DispatchInstanceCull(RHI::CommandList& cmd)
{
	const ComputePipelineHandle resetPipeline = GetComputePipeline(ComputePass_InstanceCullReset);
	const ComputePipelineHandle cullPipeline = GetComputePipeline(ComputePass_InstanceCull);
	if (!resetPipeline.IsValid() || !cullPipeline.IsValid() || !m_cullSet.IsValid())
	{
		m_gpuCullThisFrame = false;   // DrawItems 가 3단계 경로로 그림
		return;
	}
	const uint32_t batchCount = static_cast<uint32_t>(m_cullRanges.size());
	const uint32_t candidateCount = static_cast<uint32_t>(m_cullCandidateData.size());

	// 버퍼 상태는 프레임 끝에 Common 으로 돌아가므로 매 프레임 UnorderedAccess 로.
	// D3D11 은 이 전이가 지난 프레임 IA 슬롯 1 에 남은 스트림을 풂
	// (UAV 와 정점 버퍼로 동시에 꽂히면 런타임이 UAV 를 NULL 로 만듦).
	cmd.Barrier(m_cullArgs, ResourceState::UnorderedAccess);
	cmd.Barrier(m_cullStream, ResourceState::UnorderedAccess);

	cmd.SetComputePipeline(resetPipeline);
	cmd.SetComputeResourceSet(kSetInstanceCull, m_cullSet);
	cmd.Dispatch((batchCount + kInstanceCullGroupSize - 1) / kInstanceCullGroupSize, 1, 1);
	cmd.UavBarrier(m_cullArgs);   // 리셋이 쓴 InstanceCount = 0 을 컬링 CS 가 올림

	cmd.SetComputePipeline(cullPipeline);
	cmd.SetComputeResourceSet(kSetInstanceCull, m_cullSet);
	cmd.Dispatch((candidateCount + kInstanceCullGroupSize - 1) / kInstanceCullGroupSize, 1, 1);

	if (m_settings.verifyGpuCulling && m_cullReadback[0].IsValid())
	{
		// 인자 → Staging (복사는 Common 에서). 아직 읽지 못한 슬롯이면 이번 프레임은 건너뜀.
		const uint32_t slot = m_cullReadbackCursor;
		if (!m_cullPending[slot])
		{
			cmd.Barrier(m_cullArgs, ResourceState::Common);
			cmd.CopyBuffer(m_cullReadback[slot], m_cullArgs);
			m_cullExpected[slot] = m_cullExpectedScratch;
			m_cullPending[slot] = true;
			m_cullCopyFrame[slot] = m_cullFrame;
			m_cullReadbackCursor = (slot + 1) % kCullReadbackSlots;
		}
	}
	// 그리기: 인자는 간접 인자로, 스트림은 정점 버퍼로 (D3D12 는 UAV 쓰기와 그 읽기 사이의 동기화가 이 전이).
	cmd.Barrier(m_cullArgs, ResourceState::IndirectArgument);
	cmd.Barrier(m_cullStream, ResourceState::VertexBuffer);
}

void Renderer::ReadInstanceCullVerify()
{
	if (!m_settings.verifyGpuCulling || !m_cullReadback[0].IsValid())
	{
		return;
	}
	// ReadGpuClusterStats 와 같은 규칙: 가장 오래된 슬롯부터, kFrameCount 프레임 이상 지난 복사만
	// (D3D12 는 BeginFrame 이 기다렸음).
	std::vector<uint32_t> args;
	for (uint32_t k = 0; k < kCullReadbackSlots; ++k)
	{
		const uint32_t slot = (m_cullReadbackCursor + k) % kCullReadbackSlots;
		if (!m_cullPending[slot]) continue;
		if (m_cullFrame + 1 - m_cullCopyFrame[slot] < kFrameCount) break;   // 이번 프레임 번호 = m_cullFrame + 1 (BuildInstanceCull 이 올리기 전)
		const std::vector<uint32_t>& expected = m_cullExpected[slot];
		const uint32_t batchCount = static_cast<uint32_t>(expected.size());
		args.assign(static_cast<size_t>(batchCount) * (kCullArgsStride / 4), 0);
		if (!m_device->ReadStagingBuffer(m_cullReadback[slot], args.data(), batchCount * kCullArgsStride)) break;   // 아직 복사 중
		m_cullPending[slot] = false;

		uint32_t gpuTotal = 0, cpuTotal = 0, differing = 0, logged = 0;
		for (uint32_t b = 0; b < batchCount; ++b)
		{
			const uint32_t gpu = args[b * (kCullArgsStride / 4) + 1];   // InstanceCount
			gpuTotal += gpu;
			cpuTotal += expected[b];
			if (gpu != expected[b])
			{
				++differing;
				if (logged++ < 4)
				{
					Log::Warn("GPU 컬링 검증 : 배치 %u — GPU %u, CPU %u (프레임 %llu)", b, gpu, expected[b], static_cast<unsigned long long>(m_cullCopyFrame[slot]));
				}
			}
		}
		++m_cullVerifyFrames;
		if (differing > 0)
		{
			++m_cullVerifyMismatchFrames;
		}
		m_stats.gpuCullVisible = gpuTotal;
		m_stats.gpuCullExpected = cpuTotal;
		// 처음 한 번, 다른 프레임마다, 그 밖에는 60 프레임마다 한 줄.
		if (m_cullVerifyFrames == 1 || differing > 0 || m_cullVerifyFrames % 60 == 0)
		{
			Log::Info("GPU 컬링 검증 : 프레임 %llu 배치 %u — 보임 GPU %u / CPU %u, 다른 배치 %u (누적 %u 프레임 중 %u 프레임 다름)",
					  static_cast<unsigned long long>(m_cullCopyFrame[slot]), batchCount, gpuTotal, cpuTotal, differing, m_cullVerifyFrames, m_cullVerifyMismatchFrames);
		}
	}
}
