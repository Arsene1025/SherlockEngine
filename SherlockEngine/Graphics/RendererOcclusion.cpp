#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Graphics/Frustum.h"
#include "Graphics/Mesh.h"
#include "Scene/Camera.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <numeric>

using namespace DirectX;   // 이 파일 안에서만

// 가림 컬링 (2단계 Hi-Z, Renderer 의 멤버 함수를 파일만 나눔). 벽 뒤에 완전히 가려진 물체를 G-buffer 패스에서 뺌. 셰이더는 Shaders/Occlusion.hlsli.
//
//   BuildOcclusionCull      그리기 목록에서 G-buffer 로 가는 인스턴스 가능 항목 중 절두체 안에 있는 것을 후보로, 같은 키가 이어지는 구간을
//                           배치로 모아 올림 (하나뿐인 항목도 배치 하나).
//   DispatchOcclusionEarly  메인 패스 앞. 지난 프레임 피라미드·지난 카메라로 검사해 보일 것 같은 후보를 앞 패스 인자로.
//   DrawOcclusionBatches(0) G-buffer 패스 안 (DrawItems). 배치마다 간접 드로우.
//   DispatchOcclusionLate   G-buffer 패스 사이. 방금 그린 깊이로 피라미드를 만들고, 앞에서 미룬 후보를 다시 검사해 뒤 패스 인자로.
//   DrawOcclusionBatches(1) 이어지는 G-buffer 패스 (Load). 여기까지 그리면 컬링하지 않은 것과 같은 화면.
//
// 범위: 메인 뷰의 G-buffer 패스만. 그림자·비 차폐·미리보기·반사 프로브·포워드 패스와 배치에 못 드는 항목(스킨·강조·디졸브·투시·메시 LOD)은
// 원래 경로 그대로 (그 항목들의 깊이도 피라미드에 들어가므로 가리는 쪽으로는 쓰임).

namespace
{
	constexpr uint32_t kInitialOcclusionCandidates = 1024;
	constexpr uint32_t kInitialOcclusionBatches = 256;
	constexpr uint32_t kHiZGroupPixels = 64;      // HiZBuildComputeShader 의 그룹 하나
	constexpr uint32_t kHiZFloatsPerGroup = 85;   // 64 + 16 + 4 + 1

	uint32_t GrownCapacity(uint32_t current, uint32_t needed, uint32_t minimum)
	{
		uint32_t capacity = (std::max)(current, minimum);
		while (capacity < needed)
		{
			capacity *= 2;
		}
		return capacity;
	}

	uint32_t DivUp(uint32_t value, uint32_t divisor)
	{
		return (value + divisor - 1) / divisor;
	}
}

void Renderer::DestroyOcclusionCull()
{
	for (ResourceSetHandle* set : { &m_occSet, &m_hizSet })
	{
		if (set->IsValid())
		{
			m_device->DestroyResourceSet(*set);
		}
		*set = ResourceSetHandle{};
	}
	for (BufferHandle* buffer : { &m_occCB, &m_occCandidates, &m_occBatches, &m_occArgs, &m_occStream, &m_occFlags, &m_hizBuffer })
	{
		if (buffer->IsValid())
		{
			m_device->DestroyBuffer(*buffer);
		}
		*buffer = BufferHandle{};
	}
	for (uint32_t i = 0; i < kCullReadbackSlots; ++i)
	{
		if (m_occReadback[i].IsValid())
		{
			m_device->DestroyBuffer(m_occReadback[i]);
		}
		m_occReadback[i] = BufferHandle{};
		m_occPending[i] = false;
	}
	m_hizDepth = TextureHandle{};
	m_occCandidateCapacity = m_occBatchCapacity = 0;
	m_hizValid = false;
	m_occlusionThisFrame = false;
}

bool Renderer::EnsureOcclusionResources(uint32_t candidates, uint32_t batches)
{
	const uint32_t groupsX = DivUp(m_mainView.width, kHiZGroupPixels);
	const uint32_t groupsY = DivUp(m_mainView.height, kHiZGroupPixels);
	const bool sameView = m_hizDepth == m_mainView.depth && m_hizWidth == m_mainView.width && m_hizHeight == m_mainView.height;
	if (m_occSet.IsValid() && sameView && candidates <= m_occCandidateCapacity && batches <= m_occBatchCapacity)
	{
		return true;
	}
	// 셋이 버퍼·깊이 핸들을 쥐므로 하나만 바뀌어도 전부 다시 만듦 (뷰 크기가 바뀌거나 용량이 커질 때만). 피라미드 내용은 버림.
	const uint32_t candidateCapacity = GrownCapacity(m_occCandidateCapacity, candidates, kInitialOcclusionCandidates);
	const uint32_t batchCapacity = GrownCapacity(m_occBatchCapacity, batches, kInitialOcclusionBatches);
	DestroyOcclusionCull();

	const auto rawBuffer = [&](uint32_t size, uint8_t extraBind, uint32_t stride, const char* name)
	{
		return m_device->CreateBuffer(BufferDesc{ .size = size, .usage = BufferUsage::Default,
												  .bindFlags = static_cast<uint8_t>(BufferBind_Raw | BufferBind_UnorderedAccess | extraBind), .stride = stride, .debugName = name });
	};
	m_occCB = m_device->CreateBuffer(BufferDesc{ .size = sizeof(OcclusionCullConstants), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_Constant, .debugName = "CB_OcclusionCull" });
	m_occCandidates = m_device->CreateBuffer(BufferDesc{ .size = candidateCapacity * static_cast<uint32_t>(sizeof(OcclusionCandidate)), .usage = BufferUsage::Dynamic,
														 .bindFlags = BufferBind_ShaderResource, .stride = sizeof(OcclusionCandidate), .debugName = "SB_OcclusionCandidates" });
	m_occBatches = m_device->CreateBuffer(BufferDesc{ .size = batchCapacity * static_cast<uint32_t>(sizeof(CullBatch)), .usage = BufferUsage::Dynamic,
													  .bindFlags = BufferBind_ShaderResource, .stride = sizeof(CullBatch), .debugName = "SB_OcclusionBatches" });
	// 인자·스트림은 앞 패스와 뒤 패스 두 벌을 이어 담음
	m_occArgs = rawBuffer(2 * batchCapacity * kCullArgsStride, BufferBind_IndirectArgs, 0, "RB_OcclusionArgs");
	m_occStream = rawBuffer(2 * candidateCapacity * static_cast<uint32_t>(sizeof(uint32_t)), BufferBind_Vertex, sizeof(uint32_t), "VB_OcclusionStream");
	m_occFlags = rawBuffer(candidateCapacity * static_cast<uint32_t>(sizeof(uint32_t)), 0, 0, "RB_OcclusionFlags");
	m_hizBuffer = rawBuffer(groupsX * groupsY * kHiZFloatsPerGroup * static_cast<uint32_t>(sizeof(float)), 0, 0, "RB_HiZ");
	bool ok = m_occCB.IsValid() && m_occCandidates.IsValid() && m_occBatches.IsValid() && m_occArgs.IsValid() && m_occStream.IsValid() && m_occFlags.IsValid() && m_hizBuffer.IsValid();
	if (ok)
	{
		m_occSet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_OcclusionCull],
			.bindings = { { .buffer = m_occCB }, { .buffer = m_occCandidates }, { .buffer = m_occBatches }, { .buffer = m_occArgs }, { .buffer = m_occStream },
						  { .buffer = m_occFlags }, { .buffer = m_hizBuffer } },
			.debugName = "Set_OcclusionCull",
		});
		m_hizSet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_HiZBuild],
			.bindings = { { .buffer = m_occCB }, { .texture = m_mainView.depth }, { .buffer = m_hizBuffer } },
			.debugName = "Set_HiZBuild",
		});
		ok = m_occSet.IsValid() && m_hizSet.IsValid();
	}
	if (!ok)
	{
		Log::Error("가림 컬링 : 리소스 생성 실패 (후보 %u, 배치 %u). 가림 컬링 없이 그림.", candidateCapacity, batchCapacity);
		DestroyOcclusionCull();
		m_settings.occlusionCulling = false;   // 매 프레임 다시 시도하지 않음
		return false;
	}
	// 통계용 리드백. 못 만들어도 컬링은 함 (보인 수만 모름)
	for (BufferHandle& buffer : m_occReadback)
	{
		buffer = m_device->CreateBuffer(BufferDesc{ .size = 2 * batchCapacity * kCullArgsStride, .usage = BufferUsage::Staging, .bindFlags = 0, .debugName = "RB_OcclusionReadback" });
	}
	m_occCandidateCapacity = candidateCapacity;
	m_occBatchCapacity = batchCapacity;
	m_hizDepth = m_mainView.depth;
	m_hizWidth = m_mainView.width;
	m_hizHeight = m_mainView.height;
	Log::Info("가림 컬링 : 용량 후보 %u, 배치 %u, 깊이 피라미드 %ux%u 칸 (64 픽셀)", candidateCapacity, batchCapacity, groupsX, groupsY);
	return true;
}

void Renderer::BuildOcclusionCull(const Camera& camera)
{
	m_occlusionThisFrame = false;
	++m_occFrame;
	ReadOcclusionStats();
	// t21 (행렬) 이 있어야 인스턴스 VS 가 그림. 컬링 고정 중에는 고정 카메라의 절두체만 보이게 두려고 끔.
	if (!m_settings.occlusionCulling || !m_settings.instancing || m_objects.size() > m_instanceCapacity || !UseDeferred(m_mainView) || m_cullFrozen)
	{
		m_hizValid = false;
		return;
	}
	for (const ComputePassId pass : { ComputePass_OcclusionReset, ComputePass_OcclusionEarly, ComputePass_HiZBuild, ComputePass_OcclusionLate })
	{
		if (!GetComputePipeline(pass).IsValid())
		{
			m_hizValid = false;
			return;
		}
	}

	const XMMATRIX viewProj = camera.GetViewMatrix() * camera.GetProjectionMatrix();
	const Frustum frustum = Frustum::FromViewProj(viewProj);
	const XMFLOAT3 eye = camera.GetPosition();
	m_occRanges.clear();
	m_occCandidateData.clear();
	m_occBatchData.clear();
	const DrawItem* last = nullptr;
	for (const DrawItem& item : m_drawList)
	{
		if (!IsOcclusionItem(item)) continue;
		const ObjectData& object = m_objects[item.object];
		if (!frustum.Intersects(object.sphere)) continue;
		// 사이에 낀 절두체 밖 항목은 건너뛰고 이음 (PrepareInstanceRuns 와 같은 규칙)
		if (last == nullptr || !SameInstanceKey(*last, item))
		{
			const PipelineHandle pipeline = GetGBufferPipelineFor(*item.material, VertexFormat::PositionColorNormalTexcoordTangent, item.mirrored, false, true);
			if (!pipeline.IsValid())
			{
				m_hizValid = false;   // 인스턴스 PSO 가 없는 프레임은 전부 원래 경로로
				return;
			}
			m_occRanges.push_back(OcclusionBatch{ &item, pipeline, FLT_MAX });
			m_occBatchData.push_back(CullBatch{ .indexCount = item.indexCount, .startIndex = item.indexStart, .baseVertex = 0, .streamBase = static_cast<uint32_t>(m_occCandidateData.size()) });
		}
		last = &item;
		const float dx = object.sphere.x - eye.x, dy = object.sphere.y - eye.y, dz = object.sphere.z - eye.z;
		m_occRanges.back().distance = (std::min)(m_occRanges.back().distance, std::sqrt(dx * dx + dy * dy + dz * dz) - object.sphere.w);
		// 메시 경계 상자를 월드 축 정렬 상자로 (world 는 전치해 둔 값이라 행이 곧 월드 축). 경계 구는 컨테이너처럼 긴 물체에 너무 큼.
		const Bounds& bounds = item.mesh->GetBounds();
		const XMFLOAT3 c = bounds.Center();
		const XMFLOAT3 e = bounds.Extent();
		const XMFLOAT4X4& w = object.world;
		OcclusionCandidate candidate;
		candidate.center = XMFLOAT3(w._11 * c.x + w._12 * c.y + w._13 * c.z + w._14, w._21 * c.x + w._22 * c.y + w._23 * c.z + w._24, w._31 * c.x + w._32 * c.y + w._33 * c.z + w._34);
		candidate.extent = XMFLOAT3(std::fabs(w._11) * e.x + std::fabs(w._12) * e.y + std::fabs(w._13) * e.z,
									std::fabs(w._21) * e.x + std::fabs(w._22) * e.y + std::fabs(w._23) * e.z,
									std::fabs(w._31) * e.x + std::fabs(w._32) * e.y + std::fabs(w._33) * e.z);
		candidate.object = item.object;
		candidate.batch = static_cast<uint32_t>(m_occRanges.size() - 1);
		m_occCandidateData.push_back(candidate);
	}
	const uint32_t candidateCount = static_cast<uint32_t>(m_occCandidateData.size());
	const uint32_t batchCount = static_cast<uint32_t>(m_occRanges.size());
	if (candidateCount == 0 || !EnsureOcclusionResources(candidateCount, batchCount))
	{
		m_hizValid = false;
		return;
	}

	// 가까운 배치부터 그려 겹쳐 칠하기를 줄임 (그리기 목록은 PSO·재질·메시 순이라 먼 것을 먼저 칠할 수 있음). G-buffer PS 가 비싸서 상태 전환보다 이득.
	m_occOrder.resize(batchCount);
	std::iota(m_occOrder.begin(), m_occOrder.end(), 0u);
	std::stable_sort(m_occOrder.begin(), m_occOrder.end(), [&](uint32_t a, uint32_t b) { return m_occRanges[a].distance < m_occRanges[b].distance; });

	OcclusionCullConstants constants = {};
	XMStoreFloat4x4(&constants.viewProj, XMMatrixTranspose(viewProj));
	constants.prevViewProj = m_hizValid ? m_hizViewProj : constants.viewProj;
	constants.batchCount = batchCount;
	constants.candidateCount = candidateCount;
	constants.prevValid = m_hizValid ? 1u : 0u;
	constants.viewSize[0] = m_hizWidth;
	constants.viewSize[1] = m_hizHeight;
	constants.groups[0] = DivUp(m_hizWidth, kHiZGroupPixels);
	constants.groups[1] = DivUp(m_hizHeight, kHiZGroupPixels);
	m_device->UpdateBuffer(m_occCB, &constants, sizeof(constants));
	m_device->UpdateBuffer(m_occCandidates, m_occCandidateData.data(), candidateCount * static_cast<uint32_t>(sizeof(OcclusionCandidate)));
	m_device->UpdateBuffer(m_occBatches, m_occBatchData.data(), batchCount * static_cast<uint32_t>(sizeof(CullBatch)));
	m_hizViewProj = constants.viewProj;
	m_stats.occlusionBatches = batchCount;
	m_stats.occlusionCandidates = candidateCount;
	m_occlusionThisFrame = true;
}

void Renderer::DispatchOcclusionEarly(RHI::CommandList& cmd)
{
	// 버퍼 상태는 프레임 끝에 Common 으로 돌아가므로 매 프레임 UnorderedAccess 로 (피라미드의 내용은 남음)
	for (const BufferHandle buffer : { m_occArgs, m_occStream, m_occFlags, m_hizBuffer })
	{
		cmd.Barrier(buffer, ResourceState::UnorderedAccess);
	}
	cmd.SetComputePipeline(GetComputePipeline(ComputePass_OcclusionReset));
	cmd.SetComputeResourceSet(kSetOcclusion, m_occSet);
	cmd.Dispatch(DivUp(static_cast<uint32_t>(m_occRanges.size()), kInstanceCullGroupSize), 1, 1);
	cmd.UavBarrier(m_occArgs);

	cmd.SetComputePipeline(GetComputePipeline(ComputePass_OcclusionEarly));
	cmd.SetComputeResourceSet(kSetOcclusion, m_occSet);
	cmd.Dispatch(DivUp(static_cast<uint32_t>(m_occCandidateData.size()), kInstanceCullGroupSize), 1, 1);
	cmd.Barrier(m_occArgs, ResourceState::IndirectArgument);
	cmd.Barrier(m_occStream, ResourceState::VertexBuffer);
}

void Renderer::DispatchOcclusionLate(RHI::CommandList& cmd)
{
	cmd.Barrier(m_mainView.depth, ResourceState::DepthRead);
	cmd.Barrier(m_occArgs, ResourceState::UnorderedAccess);
	cmd.Barrier(m_occStream, ResourceState::UnorderedAccess);
	cmd.UavBarrier(m_hizBuffer);   // 앞 패스가 읽고 난 뒤에 덮어씀
	cmd.UavBarrier(m_occFlags);

	cmd.SetComputePipeline(GetComputePipeline(ComputePass_HiZBuild));
	cmd.SetComputeResourceSet(kSetOcclusion, m_hizSet);
	cmd.Dispatch(DivUp(m_hizWidth, kHiZGroupPixels), DivUp(m_hizHeight, kHiZGroupPixels), 1);
	cmd.UavBarrier(m_hizBuffer);

	cmd.SetComputePipeline(GetComputePipeline(ComputePass_OcclusionLate));
	cmd.SetComputeResourceSet(kSetOcclusion, m_occSet);
	cmd.Dispatch(DivUp(static_cast<uint32_t>(m_occCandidateData.size()), kInstanceCullGroupSize), 1, 1);
	cmd.Barrier(m_occStream, ResourceState::VertexBuffer);

	const uint32_t slot = m_occReadbackCursor;
	if (m_occReadback[slot].IsValid() && !m_occPending[slot])
	{
		cmd.Barrier(m_occArgs, ResourceState::Common);   // 복사는 Common 에서
		cmd.CopyBuffer(m_occReadback[slot], m_occArgs);
		m_occPending[slot] = true;
		m_occCopyFrame[slot] = m_occFrame;
		m_occCopyBatches[slot] = static_cast<uint32_t>(m_occRanges.size());
		m_occReadbackCursor = (slot + 1) % kCullReadbackSlots;
	}
	cmd.Barrier(m_occArgs, ResourceState::IndirectArgument);
	cmd.Barrier(m_mainView.depth, ResourceState::DepthWrite);
	m_hizValid = true;   // 다음 프레임의 앞 패스가 씀 (m_hizViewProj 는 BuildOcclusionCull 이 적어 둠)
}

void Renderer::DrawOcclusionBatches(RHI::CommandList& cmd, uint32_t pass)
{
	cmd.SetResourceSet(kSetFrame, m_frameSet);
	cmd.SetResourceSet(kSetObject, m_objectSet);
	cmd.SetVertexBuffer(m_occStream, 1);
	PipelineHandle lastPipeline;
	const GpuMaterial* lastMaterial = nullptr;
	const GpuMesh* lastMesh = nullptr;
	const uint32_t batchCount = static_cast<uint32_t>(m_occRanges.size());
	for (const uint32_t i : m_occOrder)
	{
		const DrawItem& item = *m_occRanges[i].item;
		if (m_occRanges[i].pipeline != lastPipeline)
		{
			lastPipeline = m_occRanges[i].pipeline;
			cmd.SetPipelineState(lastPipeline);
			++m_stats.pipelineSwitches;
		}
		if (item.gpuMaterial != lastMaterial)
		{
			lastMaterial = item.gpuMaterial;
			cmd.SetResourceSet(kSetMaterial, item.gpuMaterial->set);
			++m_stats.resourceSetSwitches;
		}
		if (item.gpuMesh != lastMesh)
		{
			lastMesh = item.gpuMesh;
			cmd.SetVertexBuffer(item.gpuMesh->vertexBuffer);
			cmd.SetIndexBuffer(item.gpuMesh->indexBuffer, item.gpuMesh->indexFormat);
			++m_stats.meshSwitches;
		}
		UploadObjectConstants(item.object, true);   // b1 은 배치의 첫 오브젝트 것 (DrawItems 의 drawRun 과 같은 이유)
		cmd.DrawIndexedInstancedIndirect(m_occArgs, (pass * batchCount + i) * kCullArgsStride);
		++m_stats.draws;
		++m_stats.gbufferDraws;
	}
}

void Renderer::ReadOcclusionStats()
{
	// ReadInstanceCullVerify 와 같은 규칙: 오래된 슬롯부터, kFrameCount 프레임 이상 지난 복사만. 기다리지 않음.
	constexpr uint32_t kWords = kCullArgsStride / 4;
	std::vector<uint32_t>& args = m_occReadScratch;
	for (uint32_t k = 0; k < kCullReadbackSlots; ++k)
	{
		const uint32_t slot = (m_occReadbackCursor + k) % kCullReadbackSlots;
		if (!m_occPending[slot]) continue;
		if (m_occFrame - m_occCopyFrame[slot] < kFrameCount) break;
		const uint32_t batches = m_occCopyBatches[slot];
		args.assign(static_cast<size_t>(2) * batches * kWords, 0);
		if (!m_device->ReadStagingBuffer(m_occReadback[slot], args.data(), static_cast<uint32_t>(args.size() * sizeof(uint32_t)))) break;
		m_occPending[slot] = false;
		m_occVisible[0] = m_occVisible[1] = m_occTriangles = 0;
		for (uint32_t i = 0; i < 2 * batches; ++i)
		{
			m_occVisible[i / batches] += args[i * kWords + 1];
			m_occTriangles += args[i * kWords] / 3 * args[i * kWords + 1];
		}
	}
	if (!m_hizValid) return;   // 지난 프레임에 돌지 않았으면 낡은 값
	m_stats.occlusionEarly = m_occVisible[0];
	m_stats.occlusionLate = m_occVisible[1];
	m_stats.triangles += m_occTriangles;
}
