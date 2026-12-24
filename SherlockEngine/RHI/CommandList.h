#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "RHI/Handle.h"
#include "RHI/PipelineTypes.h"
#include "RHI/RenderPassTypes.h"

// RHI::CommandList — GPU 명령을 기록하는 곳.
//
// D3D11 백엔드: ImmediateContext 의 얇은 래퍼. "기록"이 곧 실행.
// D3D12 백엔드: 명령이 D3D12 그래픽스 커맨드 리스트에 쌓였다가 ExecuteCommandLists 로 제출됨.
//
// 이 헤더는 D3D 헤더를 include 하지 않음. 폴더 규칙: RHI/ 는 선언만, 구현은 RHI/D3D11/ 과 RHI/D3D12/.
namespace RHI
{
	class CommandList
	{
	public:
		struct Stats
		{
			uint32_t renderPasses = 0;
			uint32_t barriers = 0;
			uint32_t srvUnbinds = 0;   // 렌더 패스 시작·UAV 전이 때 겹쳐서 바인딩을 풀어 준 SRV 수
			uint32_t dispatches = 0;
			uint32_t uavUnbinds = 0;   // 렌더 패스 시작·상태 전이 때 겹쳐서 바인딩을 풀어 준 UAV 수 (D3D11)
			uint32_t events = 0;       // 이번 프레임에 연 디버그 마커 수 (렌더 패스 마커 포함)
			uint32_t draws = 0;            // 드로우 호출 수 (간접 포함. ImGui 는 API 를 직접 불러 세지 않음)
			uint32_t indirectDraws = 0;    // 그중 간접 드로우
			uint32_t pipelineSwitches = 0; // 실제로 다른 PSO 로 바꾼 수 (컴퓨트 포함)
		};

		virtual ~CommandList() = default;

		// ---- 렌더 패스 ----
		// 타깃 바인딩 + Load op(클리어) + 뷰포트. 패스 밖에서 Draw 를 부르면 에러 로그(1회)를 남기고 무시됨.
		virtual void BeginRenderPass(const RenderPassDesc& desc) = 0;
		virtual void EndRenderPass() = 0;
		virtual bool IsInRenderPass() const = 0;

		// 현재 렌더 패스의 뷰포트를 바꿈. 같은 패스 안에서 여러 번 불러도 됨 (섀도 아틀라스의 타일마다 호출).
		//  - 렌더 패스 안에서만 유효함. 밖에서 부르면 에러 로그를 한 번 남기고 무시함.
		//  - width/height 가 0 이면 이 패스의 첫 attachment 크기를 씀 (RenderPassDesc::viewport 와 같은 규칙).
		//  - D3D12 는 시저 사각형도 같은 영역으로 함께 바꿈 (시저가 없으면 아무것도 안 그려짐).
		//    D3D11 은 PSO 의 scissorEnable 이 기본 false 라 뷰포트만 바꿈.
		virtual void SetViewport(const Viewport& viewport) = 0;

		// ---- 상태·바인딩 ----
		virtual void SetPipelineState(PipelineHandle handle) = 0;
		// 스텐실 참조값 (DepthStencilDesc 의 스텐실 테스트·Replace 가 쓰는 값). PSO 밖의 동적 상태:
		//  - PSO 를 바꿔도 유지됨. D3D12 는 원래 그렇고 (OMSetStencilRef), D3D11 은 참조값이 OMSetDepthStencilState 의
		//    인자라 PSO 를 바인딩할 때마다 덮이므로 커맨드 리스트가 값을 기억했다가 같이 넘김.
		//  - BeginRenderPass 가 0 으로 되돌림 (패스마다 처음 상태가 같도록). 렌더 패스 안팎 어디서든 부를 수 있음.
		virtual void SetStencilRef(uint8_t ref) = 0;
		// 리소스 셋의 모든 슬롯을 바인딩함.
		//   D3D11  슬롯마다 *SSet*.
		//   D3D12  SetGraphicsRootDescriptorTable.
		// setIndex 는 PipelineStateDesc::bindingLayouts 의 인덱스 (0 ≤ setIndex < kMaxBindingSets)이며,
		// 그 자리의 레이아웃으로 만든 셋이어야 함.
		// 커맨드 리스트는 인덱스마다 셋 하나를 기억하므로, 레이아웃 종류가 몇 개든 (패스마다 다른 레이아웃을 써도)
		// 한 PSO 가 쓰는 셋 수만 kMaxBindingSets 이하면 됨.
		// PSO 를 바꿔도 같은 인덱스에 같은 레이아웃을 쓰면 다시 부를 필요 없음.
		virtual void SetResourceSet(uint32_t setIndex, ResourceSetHandle handle) = 0;
		virtual void SetVertexBuffer(BufferHandle handle, uint32_t slot = 0, uint32_t offset = 0) = 0;   // stride 는 desc.stride 를 씀
		virtual void SetIndexBuffer(BufferHandle handle, Format indexFormat = Format::R32_UINT) = 0;

		// ---- 드로우 ----
		virtual void DrawIndexed(uint32_t indexCount, uint32_t startIndex = 0, int32_t baseVertex = 0) = 0;
		// 같은 인덱스 범위를 instanceCount 번 그림
		// (docs/features/rhi-features/rhi-features-plan.html 3단계).
		// 인스턴스마다 다른 값은 인스턴스 단위 정점 속성(VertexAttribute::perInstance)으로 받음 —
		// 그 속성에는 startInstance 가 더해짐.
		// SV_InstanceID 는 두 API 모두 startInstance 를 더하지 않고 0 부터 셈.
		virtual void DrawIndexedInstanced(uint32_t indexCount, uint32_t instanceCount, uint32_t startIndex, int32_t baseVertex, uint32_t startInstance) = 0;
		// 인덱스 없는 드로우.
		// 정점 버퍼 없이 VS 가 SV_VertexID 로 위치를 만드는 패스(스카이박스의 전체 화면 삼각형)에 씀.
		// 그런 PSO 는 vertexLayout.attributeCount = 0 으로 만듦 (입력 레이아웃 없음).
		virtual void Draw(uint32_t vertexCount, uint32_t startVertex = 0) = 0;
		// 인자를 GPU 버퍼에서 읽는 Draw.
		// args 의 offsetBytes 위치에 uint 4개 {VertexCountPerInstance, InstanceCount,
		// StartVertexLocation, StartInstanceLocation} (D3D12_DRAW_ARGUMENTS 와 같은 배치).
		// 컴퓨트가 개수를 정하는 경로(GPU 파티클)에 씀 — CPU 가 개수를 읽어 오지 않아도 됨.
		// Draw 와 같이 렌더 패스 안에서만 유효함.
		// args 는 BufferBind_IndirectArgs 버퍼이고 Barrier(args, IndirectArgument) 뒤여야 함.
		// offsetBytes 는 4 의 배수.
		virtual void DrawInstancedIndirect(BufferHandle args, uint32_t offsetBytes = 0) = 0;
		// 인덱스판 (docs/features/rhi-features/rhi-features-plan.html 4단계).
		// args 의 offsetBytes 위치에 값 5개 (BaseVertexLocation 만 int, 나머지는 uint)
		// {IndexCountPerInstance, InstanceCount, StartIndexLocation, BaseVertexLocation, StartInstanceLocation}
		// (D3D12_DRAW_INDEXED_ARGUMENTS, 20 B).
		// 버퍼·상태 규칙은 DrawInstancedIndirect 와 같음.
		// 호출 하나에 드로우 하나 (D3D11 에 multi-draw 가 없어 count 버퍼는 안 씀).
		virtual void DrawIndexedInstancedIndirect(BufferHandle args, uint32_t offsetBytes = 0) = 0;

		// ---- 컴퓨트 ----
		// 렌더 패스 밖에서만 유효함 (안에서 부르면 에러 로그 1회 후 무시).
		// 그래픽스와 바인딩 상태가 따로임: D3D12 는 컴퓨트 루트 시그니처·루트 인자가 그래픽스와 별개라,
		// SetResourceSet 으로 꽂은 셋은 Dispatch 에 보이지 않음.
		// 반드시 SetComputeResourceSet 으로 꽂을 것 (setIndex = ComputePipelineDesc::bindingLayouts 의 인덱스).
		// UAV 로 쓸 텍스처는 Dispatch 전에 Barrier(tex, UnorderedAccess) 를, 결과를 읽기 전에
		// Barrier(tex, ShaderResource) 를 호출할 것 — D3D11 은 이때 겹치는 SRV·UAV 바인딩을 풀어 줌.
		virtual void SetComputePipeline(ComputePipelineHandle handle) = 0;
		virtual void SetComputeResourceSet(uint32_t setIndex, ResourceSetHandle handle) = 0;
		virtual void Dispatch(uint32_t groupsX, uint32_t groupsY = 1, uint32_t groupsZ = 1) = 0;
		// 그룹 수를 GPU 버퍼에서 읽는 Dispatch. args 의 offsetBytes 위치에 uint 3개 {X, Y, Z}.
		// Dispatch 와 같이 렌더 패스 밖에서만.
		// 버퍼 조건은 DrawInstancedIndirect 와 같음 (IndirectArgs + IndirectArgument 상태, 4 의 배수 오프셋).
		virtual void DispatchIndirect(BufferHandle args, uint32_t offsetBytes = 0) = 0;

		// ---- 전이·복사 ----
		// 텍스처를 after 상태로 전이함.
		// 현재 상태는 백엔드가 텍스처마다 추적하므로 호출 코드는 "이제 무엇으로 쓸지"만 말함
		// (이미 그 상태면 아무 일도 없음).
		//   D3D11  상태 기록만.
		//   D3D12  ResourceBarrier(Transition).
		// DepthRead 는 TextureBind_DepthStencil 텍스처만 됨 (아니면 에러 로그 후 무시).
		// 이 상태 하나로 읽기 전용 깊이 패스에 쓰면서 같은 깊이를 셰이더(그래픽스·컴퓨트)에서 SRV 로도 읽을 수 있음.
		virtual void Barrier(TextureHandle texture, ResourceState after) = 0;
		// UAV → UAV 의존.
		// 같은 텍스처를 UAV 로 연달아 쓰는 두 Dispatch 사이에서, 앞 Dispatch 의 쓰기가 끝나고
		// 보이게 된 뒤에 뒤 Dispatch 를 시작하게 함.
		// 상태는 바꾸지 않음 (Barrier 는 이미 그 상태면 아무 일도 하지 않아 따로 둠).
		// 텍스처가 UnorderedAccess 상태여야 함.
		// 다른 텍스처·다른 밉에 쓰거나, 사이에 SRV 전이가 있으면 이 배리어는 필요 없음.
		//   D3D11  드라이버가 알아서 하므로 할 일 없음.
		//   D3D12  ResourceBarrier(UAV).
		virtual void UavBarrier(TextureHandle texture) = 0;
		// 버퍼판 (BufferBind_UnorderedAccess · BufferBind_IndirectArgs 버퍼).
		// 규칙은 텍스처와 같음: 버퍼마다 상태를 추적하고 after 만 말함.
		// 쓸 수 있는 상태:
		//   Common, ShaderResource,
		//   UnorderedAccess (BufferBind_UnorderedAccess 필요),
		//   IndirectArgument (BufferBind_IndirectArgs 필요).
		// 복사 상태는 CopyBuffer 가 알아서 정함.
		// 컴퓨트가 간접 인자를 쓰는 흐름: UnorderedAccess → Dispatch → IndirectArgument → *Indirect.
		// 프레임이 끝나면 상태가 Common 으로 돌아감 — D3D12 는 ExecuteCommandLists 가 끝날 때 버퍼가
		// COMMON 으로 감쇠(decay)하므로 D3D11 도 같게 맞춤. 따라서 프레임마다 처음 쓰기 전에 다시 Barrier 해야 함.
		virtual void Barrier(BufferHandle buffer, ResourceState after) = 0;
		virtual void UavBarrier(BufferHandle buffer) = 0;
		// 크기가 같은 두 버퍼 사이의 전체 복사. 두 버퍼는 Common (또는 이번 프레임에 이미 같은 복사 상태)이어야 함 —
		// 복사 뒤 상태는 dst = CopyDest, src = CopySource 로 기록됨 (D3D12 의 암묵 승격과 같음).
		virtual void CopyBuffer(BufferHandle dst, BufferHandle src) = 0;

		// ---- GPU 타임스탬프 (Profiler) ----
		// 이 시점의 GPU 시각을 slot 에 기록함 (0 ≤ slot < kMaxTimestamps, 프레임 안에서 증가 순서로).
		// 결과는 Device::GetTimestampResults 로 몇 프레임 뒤에 읽음. 렌더 패스 안팎 어디서든 부를 수 있음.
		virtual void WriteTimestamp(uint32_t slot) = 0;

		// ---- 파이프라인 통계 (Profiler) ----
		// 두 호출 사이의 그래픽스 작업량(삼각형, 셰이더 실행 수)을 slot 에 기록함 (0 ≤ slot < kMaxPipelineStats).
		// 한 프레임에 slot 마다 한 번, 서로 겹치지 않게. 결과는 Device::GetPipelineStatsResults 로 몇 프레임 뒤에 읽음.
		virtual void BeginPipelineStats(uint32_t slot) = 0;
		virtual void EndPipelineStats(uint32_t slot) = 0;

		// ---- 디버그 마커 (RenderDoc·PIX 의 이벤트 트리) ----
		// GPU 는 아무 일도 하지 않고, 캡처 도구만 이 이름으로 명령을 묶어 보여 줌.
		// 타임스탬프와 달리 개수 제한이 없고 시간을 재지 않음.
		// name 은 UTF-8 이고 호출 동안만 유효하면 됨 (백엔드가 복사함).
		// 렌더 패스 안팎·컴퓨트 어디서든 부를 수 있으나 짝은 같은 프레임 안에서 맞아야 함 —
		// EndEvent 과잉은 에러 로그(1회) 후 무시, 프레임 끝까지 열린 마커는 Device::EndFrame 이 에러 로그(1회) 후 닫음.
		//   D3D11  ID3DUserDefinedAnnotation.
		//   D3D12  ID3D12GraphicsCommandList::BeginEvent (PIX 의 UTF-16 문자열 형식).
		// BeginRenderPass 는 RenderPassDesc::debugName 이 있으면 패스 마커를 스스로 열고 EndRenderPass 가 닫음
		// (바로 바깥 마커와 이름이 같으면 열지 않음 — GpuProfileScope("MainPass") 안의 "MainPass" 패스).
		virtual void BeginEvent(const char* name) = 0;
		virtual void EndEvent() = 0;
		// 검증용: log 가 null 이 아니면 그 뒤 BeginEvent 마다 "깊이만큼 들여쓴 이름"을 한 줄씩 붙임 (캡처 도구 없이
		// 이벤트 트리를 보려고 씀 — EditorAutomation 의 --log-markers). null 을 넘기면 멈춤. 소유권 없음.
		virtual void SetEventLog(std::vector<std::string>* log) = 0;


		virtual const Stats& GetStats() const = 0;
		virtual void ResetStats() = 0;
	};

	// RAII 마커. 시간까지 재려면 GpuProfileScope (Core/Profiler.h) — 그쪽도 같은 마커를 엶.
	class GpuEventScope
	{
	public:
		GpuEventScope(CommandList& cmd, const char* name)
			: m_cmd(cmd)
		{
			m_cmd.BeginEvent(name);
		}
		~GpuEventScope() { m_cmd.EndEvent(); }
		GpuEventScope(const GpuEventScope&) = delete;
		GpuEventScope& operator=(const GpuEventScope&) = delete;
	private:
		CommandList& m_cmd;
	};
}
