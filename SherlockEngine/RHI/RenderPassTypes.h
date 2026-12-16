#pragma once
#include <cstdint>
#include "RHI/Handle.h"
#include "RHI/PipelineTypes.h"   // kMaxRenderTargets

// 렌더 패스와 리소스 상태. D3D 헤더 없음.
//
// RenderPass = "어느 타깃에, 어떤 클리어로 시작하고, 끝날 때 무엇을 남기는가".
// D3D11에서는 OMSetRenderTargets + Clear*View + RSSetViewports 로 풀리고,
// D3D12에서는 같은 호출(OMSetRenderTargets + ClearRenderTargetView)로 풀리거나
// D3D12 커맨드 리스트의 BeginRenderPass 가 받는 BEGINNING/ENDING_ACCESS 로 바뀜.
// Vulkan/Metal의 load/store op 와 같은 개념임. 타일 GPU에서는 DontCare 가
// 실제로 대역폭을 아끼지만 데스크톱 D3D11에서는 힌트일 뿐임.

enum class LoadOp : uint8_t
{
	Load,       // 이전 내용을 유지
	Clear,      // clearColor / clearDepth 로 지움
	DontCare,   // 이전 내용이 필요 없음 (전부 덮어쓸 때). D3D11: 아무것도 안 함
};

enum class StoreOp : uint8_t
{
	Store,      // 패스가 끝난 뒤에도 내용이 필요함
	DontCare,   // 버려도 됨 (예: MSAA 리졸브 뒤의 원본). D3D11: 아무것도 안 함
};

struct ColorAttachment
{
	TextureHandle texture;
	LoadOp load = LoadOp::Clear;
	StoreOp store = StoreOp::Store;
	bool srgbView = false;                              // UNORM 백버퍼를 sRGB 뷰로 씀
	float clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };   // 선형 값
};

struct DepthAttachment
{
	TextureHandle texture;   // 비어 있으면 깊이 없음 (UI 패스)
	LoadOp load = LoadOp::Clear;
	StoreOp store = StoreOp::Store;
	float clearDepth = 1.0f;
	uint8_t clearStencil = 0;
	// 읽기 전용 깊이: 깊이 테스트만 하고 쓰지 않음.
	// 같은 텍스처를 이 패스의 셰이더가 SRV 로 동시에 읽을 수 있음 (소프트 파티클).
	// 텍스처는 ResourceState::DepthRead 여야 하고 load 는 Load 만 됨 —
	// Clear·DontCare 는 에러 로그 후 지우지 않고 시작함.
	// 깊이 쓰기를 켠 PSO 로 그리면 에러 로그 후 그 드로우를 건너뜀.
	// D3D11: D3D11_DSV_READ_ONLY_DEPTH(|STENCIL) DSV.
	// D3D12: D3D12_DSV_FLAG_READ_ONLY_DEPTH(|STENCIL) DSV.
	bool readOnly = false;
};

struct Viewport
{
	float x = 0.0f;
	float y = 0.0f;
	float width = 0.0f;   // 0 이면 첫 attachment 의 크기를 씀
	float height = 0.0f;
	float minDepth = 0.0f;
	float maxDepth = 1.0f;
};

struct RenderPassDesc
{
	ColorAttachment colors[kMaxRenderTargets];
	uint8_t colorCount = 0;
	DepthAttachment depth;
	Viewport viewport;
	const char* debugName = nullptr;
};

// 리소스 상태 (D3D12_RESOURCE_STATES 의 부분집합).
//
// D3D11은 드라이버가 상태를 추적하므로 Barrier 는 상태를 기록만 함
// (예외: UAV 상태에 드나들 때 겹치는 SRV·UAV 바인딩을 풂 — D3D11CommandList::Barrier).
// 그래도 호출을 넣는 이유: 그림자 맵처럼 "DSV로 쓰고 → SRV로 읽는" 전이가 있는 리소스가
// 어디서 상태를 바꾸는지 코드에 적혀 있어야 D3D12 백엔드가 그 자리에 ResourceBarrier 를 넣을 수 있음.
// Barrier 는 after 만 받고 before 는 리소스가 기억함.
// 두 백엔드는 바인딩·드로우 때 추적 상태가 맞지 않으면
// (예: SRV 로 읽는데 UnorderedAccess 상태) 에러 로그를 남겨 실수를 미리 잡음.
enum class ResourceState : uint8_t
{
	Common,
	RenderTarget,
	DepthWrite,
	ShaderResource,
	CopySource,
	CopyDest,
	Present,
	UnorderedAccess,    // 컴퓨트가 UAV 로 씀. Dispatch 전에 이 상태로, 결과를 읽기 전에 ShaderResource 로 전이
	IndirectArgument,   // Draw*Indirect / DispatchIndirect 가 인자를 읽음 (BufferBind_IndirectArgs 버퍼 전용)
	// 정점 버퍼로 읽음 (상태 추적 버퍼 중 BufferBind_Vertex 가 있는 것 — 컴퓨트가 UAV 로 쓴 뒤 IA 가 읽을 때).
	// D3D12: VERTEX_AND_CONSTANT_BUFFER. D3D11: 겹치는 UAV 바인딩을 풂.
	// 보통 정점 버퍼(상태 추적 안 함)에는 쓰지 않음.
	VertexBuffer,
	// 깊이를 읽기만 함.
	// 읽기 전용 DSV(DepthAttachment::readOnly) 와 SRV(모든 스테이지, 컴퓨트 포함)를 동시에 씀.
	// TextureBind_DepthStencil 텍스처 전용.
	// D3D12: DEPTH_READ | PIXEL_SHADER_RESOURCE | NON_PIXEL_SHADER_RESOURCE
	// (TextureBind_ShaderResource 가 없는 깊이는 DENY_SHADER_RESOURCE 라 DEPTH_READ 만 씀).
	DepthRead,
};

inline const char* ToString(ResourceState state)
{
	switch (state)
	{
	case ResourceState::Common:           return "Common";
	case ResourceState::RenderTarget:     return "RenderTarget";
	case ResourceState::DepthWrite:       return "DepthWrite";
	case ResourceState::ShaderResource:   return "ShaderResource";
	case ResourceState::CopySource:       return "CopySource";
	case ResourceState::CopyDest:         return "CopyDest";
	case ResourceState::Present:          return "Present";
	case ResourceState::UnorderedAccess:  return "UnorderedAccess";
	case ResourceState::IndirectArgument: return "IndirectArgument";
	case ResourceState::VertexBuffer:     return "VertexBuffer";
	case ResourceState::DepthRead:        return "DepthRead";
	default:                              return "?";
	}
}
