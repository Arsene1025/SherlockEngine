#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "Graphics/ShaderConstants.h"
#include "Core/Profiler.h"

// 선택 외곽선 (Renderer 의 멤버 함수를 파일만 나눠 구현함).
// 계획: docs/features/rhi-features/rhi-features-plan.html 2단계, 공부 문서: docs/study/stencil-outline-study.html.
//
// 스텐실 두 번 그리기:
//   1. 찍기    고른 오브젝트를 그대로 그리되 색은 쓰지 않고 스텐실에만 1 을 씀
//              (스텐실 Always / Replace, 색 쓰기 마스크 0).
//   2. 외곽선  같은 오브젝트를 법선 방향으로 몇 픽셀 부풀려 다시 그림.
//              스텐실이 1 이 아닌 곳 (NotEqual) 만 통과 → 원래 실루엣 안쪽은 지워지고 바깥 테두리만 남음.
// 두 드로우 사이에 PSO 가 바뀌어도 참조값 1 은 그대로 남음 (RHI::CommandList::SetStencilRef 의 규칙) —
// 그래서 SetStencilRef 는 패스 안에서 한 번만 부름.
//
// 톤 패스 뒤 최종 출력(LDR)에 그림. HDR 단계에 그리면 TAA 가 선을 섞고 블룸이 번지고 노출이 색을 바꿈.
// 깊이 테스트는 끔 — 가려진 부분의 외곽선도 보임
// (에디터 선택 표시. 가려진 쪽을 숨기려면 외곽선 PSO 에 깊이 테스트를 켜면 됨).
// 메인 뷰의 깊이 텍스처는 D24S8 이고 프레임마다 깊이와 함께 스텐실도 0 으로 지워지므로
// (ClearDepthStencilView 의 CLEAR_STENCIL) 지난 프레임 표시가 남지 않음.

using namespace DirectX;

PipelineHandle Renderer::GetOutlinePipeline(bool skinned, bool mark)
{
	const bool srgb = m_settings.srgbOutput;
	PipelineHandle& cached = m_outlinePipelines[skinned ? 1 : 0][mark ? 1 : 0][srgb ? 1 : 0];
	if (cached.IsValid()) return cached;

	PipelineStateDesc desc = m_passDesc[skinned ? Pass_OutlineSkin : Pass_Outline];
	desc.vertexLayout = GetVertexLayout(skinned ? VertexFormat::PositionColorNormalTexcoordTangentSkin : VertexFormat::PositionColorNormalTexcoordTangent);
	// 톤 패스와 같은 타깃·같은 뷰 (sRGB 출력이면 sRGB 뷰 — 선형 색을 하드웨어가 인코딩함). 깊이는 메인 뷰의 D24S8.
	desc.rtvFormats[0] = srgb ? Format::R8G8B8A8_UNORM_SRGB : Format::R8G8B8A8_UNORM;
	desc.rtvCount = 1;
	desc.dsvFormat = Format::D24_UNORM_S8_UINT;
	// 컬링 없음: 부풀린 껍질은 오목한 곳에서 앞면만으로는 틈이 생김.
	// 찍기도 뒷면까지 찍어서 미러(음수 스케일) 판정이 필요 없게 함.
	desc.rasterizer.cull = CullMode::None;
	// 깊이: 테스트·쓰기 모두 끔 (가려진 부분도 표시). 스텐실만 씀.
	desc.depthStencil.depthEnable = false;
	desc.depthStencil.depthWrite = false;
	desc.depthStencil.stencilEnable = true;
	StencilFaceDesc face;
	if (mark)
	{
		// 찍기: 그려지는 모든 픽셀에서 스텐실 비트 0x01 = 참조값 (1). 색은 쓰지 않음.
		// 비트 0x02 (데칼 제외, docs/features/decal/decal-plan.html 4단계) 는 건드리지 않음.
		face.func = CompareFunc::Always;
		face.passOp = StencilOp::Replace;
		desc.depthStencil.stencilReadMask = 0x01;
		desc.depthStencil.stencilWriteMask = 0x01;
		desc.blend.rt[0].writeMask = 0;
	}
	else
	{
		// 외곽선: 스텐실 비트 0x01 ≠ 참조값 (1) 인 픽셀만 색을 씀
		// (읽기 마스크 0x01 — 데칼 제외 비트 0x02 는 보지 않음).
		// 스텐실은 바꾸지 않음 (Keep, 쓰기 마스크 0).
		face.func = CompareFunc::NotEqual;
		desc.depthStencil.stencilReadMask = 0x01;
		desc.depthStencil.stencilWriteMask = 0;
	}
	desc.depthStencil.front = face;
	desc.depthStencil.back = face;
	cached = m_device->CreatePipeline(desc);
	return cached;
}

void Renderer::RenderOutlinePass(RHI::CommandList& cmd, TextureHandle output, TextureHandle depth, uint32_t width, uint32_t height)
{
	// depth: 출력 크기 깊이 (메인 뷰, 또는 TSR 출력 뷰 — 렌더 스케일 < 1 이면 TSR 깊이 PS 가 만든 것)
	if (!output.IsValid() || !depth.IsValid() || !m_outlineSet.IsValid()) return;

	// 대상 드로우를 먼저 고름 (오브젝트 하나가 서브메시 여러 개, 자식 오브젝트까지). 없으면 패스를 열지 않음.
	m_outlineItems.clear();
	for (uint32_t i = 0; i < m_drawList.size(); ++i)
	{
		const DrawItem& item = m_drawList[i];
		if (m_objects[item.object].outlined)
		{
			m_outlineItems.push_back(i);
		}
	}
	if (m_outlineItems.empty()) return;

	const PipelineHandle markStatic = GetOutlinePipeline(false, true);
	const PipelineHandle markSkin = GetOutlinePipeline(true, true);
	const PipelineHandle lineStatic = GetOutlinePipeline(false, false);
	const PipelineHandle lineSkin = GetOutlinePipeline(true, false);
	if (!markStatic.IsValid() || !markSkin.IsValid() || !lineStatic.IsValid() || !lineSkin.IsValid()) return;

	// 톤 패스가 출력을 ShaderResource(에디터)·RenderTarget(게임) 으로 남김. 깊이는 DepthRead (HDR 후처리가 읽음).
	// 스텐실을 써야 하므로 쓰기 가능한 DSV — 읽기 전용 DSV 는 D24S8 에서 스텐실까지 읽기 전용이 됨.
	const ResourceState outputBefore = IsOffscreen() ? ResourceState::ShaderResource : ResourceState::RenderTarget;
	cmd.Barrier(output, ResourceState::RenderTarget);
	cmd.Barrier(depth, ResourceState::DepthWrite);
	const RenderPassDesc pass{
		.colors = { { .texture = output, .load = LoadOp::Load, .srgbView = m_settings.srgbOutput } },
		.colorCount = 1,
		.depth = { .texture = depth, .load = LoadOp::Load },
		.debugName = "OutlinePass",
	};
	cmd.BeginRenderPass(pass);
	cmd.SetResourceSet(kSetFrame, m_frameSet);
	cmd.SetResourceSet(kSetObject, m_objectSet);
	cmd.SetResourceSet(kSetOutline, m_outlineSet);

	OutlineConstants constants;
	constants.color = XMFLOAT4(m_outlineColor.x, m_outlineColor.y, m_outlineColor.z, 1.0f);
	constants.params = XMFLOAT4(0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f);

	// 두 단계를 고른 오브젝트 전체에 대해 차례로 함 (드로우마다 찍기 → 외곽선이 아니라).
	// 서브메시·자식끼리 실루엣이 합쳐져서 한 오브젝트의 외곽선이 다른 서브메시 안쪽에 그려지지 않음.
	const auto drawAll = [&](PipelineHandle staticPipeline, PipelineHandle skinPipeline)
	{
		PipelineHandle lastPipeline;
		const GpuMesh* lastMesh = nullptr;
		for (uint32_t index : m_outlineItems)
		{
			const DrawItem& item = m_drawList[index];
			const PipelineHandle pipeline = m_objects[item.object].skinned ? skinPipeline : staticPipeline;
			if (pipeline != lastPipeline)
			{
				cmd.SetPipelineState(pipeline);
				lastPipeline = pipeline;
				++m_stats.pipelineSwitches;
			}
			if (item.gpuMesh != lastMesh)
			{
				cmd.SetVertexBuffer(item.gpuMesh->vertexBuffer);
				cmd.SetIndexBuffer(item.gpuMesh->indexBuffer, item.gpuMesh->indexFormat);
				lastMesh = item.gpuMesh;
				++m_stats.meshSwitches;
			}
			UploadObjectConstants(item.object, false);   // b1 (+ 스키닝이면 b7). 지난 프레임 값은 쓰지 않음
			cmd.DrawIndexed(item.indexCount, item.indexStart, 0);
			m_stats.triangles += item.indexCount / 3;
			++m_stats.draws;
			++m_stats.outlineDraws;
		}
	};

	// 1. 찍기 (두께 0)
	m_device->UpdateBuffer(m_outlineCB, &constants, sizeof(constants));
	cmd.SetStencilRef(1);
	drawAll(markStatic, markSkin);
	// 2. 외곽선 (두께 m_outlineWidth 픽셀). 참조값은 PSO 가 바뀌어도 1 그대로.
	constants.params.x = m_outlineWidth;
	m_device->UpdateBuffer(m_outlineCB, &constants, sizeof(constants));
	drawAll(lineStatic, lineSkin);

	cmd.EndRenderPass();   // 다음 BeginRenderPass 가 참조값을 0 으로 되돌림
	cmd.Barrier(depth, ResourceState::DepthRead);
	cmd.Barrier(output, outputBefore);
}
