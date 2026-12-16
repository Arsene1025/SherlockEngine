#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include <algorithm>
#include <string>

// 화면 공간 반사 (SSR, Renderer 의 멤버 함수를 파일만 나눠 구현함).
// 설계: docs/features/puddle-water/puddle-water-plan.html (3.1·3.2·4.1·4.3·4.4).
//
// 디퍼드 프레임 (RenderDeferredScene) 의 디퍼드 라이팅·피부 SSS 블러 뒤, 포워드 앞에서 뷰마다:
//   1. SsrTrace      컴퓨트. 매끈한 G-buffer 픽셀 (셰이딩 모델 0, 클리어코트 0, 거칠기 ≤ 상한) 의
//                    반사 광선을 화면 위에서 선형 진행 + 이진 탐색으로 깊이 버퍼와 맞추고,
//                    맞은 자리의 hdr 색과 신뢰도를 ssrColor 에 씀 (Shaders/SsrTraceComputeShader.hlsl).
//   2. SsrComposite  풀스크린 PS. 디퍼드 라이팅이 더해 둔 큐브맵 반사 P·W·I·ao 를 빼고
//                    SSR 색 S·W·ao 를 신뢰도만큼 더함 (hdr 가산).
//                    W (프레넬 포함) 는 큐브맵 반사와 같은 BRDF 항 (Shaders/SsrCompositePixelShader.hlsl).
// 포워드 경로는 노멀·거칠기 버퍼가 없어 SSR 을 하지 않음.

namespace
{
	uint32_t DivUp(uint32_t value, uint32_t divisor)
	{
		return (value + divisor - 1) / divisor;
	}
}

bool Renderer::UseSsr(ViewTarget& view)
{
	if (!m_postSettings.ssrEnabled || !UseDeferred(view)) return false;
	if (m_settings.debugView != 0 && m_settings.debugView != 24) return false;   // 다른 디버그 뷰는 라이팅 결과가 아님
	if (!GetComputePipeline(ComputePass_SsrTrace).IsValid()) return false;      // 컴퓨트가 없는 백엔드
	if (!GetSsrCompositePipeline(m_settings.debugView == 24).IsValid()) return false;
	return EnsureSsrTargets(view);
}

bool Renderer::EnsureSsrTargets(ViewTarget& view)
{
	if (view.HasSsr()) return true;
	if (view.ssrFailed) return false;
	const std::string base = view.dofName;   // 뷰 이름 앞머리 (CreateViewTarget 이 채움)
	{
		const std::string name = base + "_SsrColor";
		view.ssrColor = m_device->CreateTexture(TextureDesc{
			.width = view.width,
			.height = view.height,
			.format = Format::R16G16B16A16_FLOAT,
			.mipLevels = 1,
			.bindFlags = TextureBind_ShaderResource | TextureBind_UnorderedAccess,
			.debugName = name.c_str(),
		});
	}
	bool ok = view.ssrColor.IsValid();
	if (ok)
	{
		// 순서 = CreateLayouts 의 Layout_SsrTrace 슬롯 순서: b0, b4, t23, t26, t27, t28, t32, t13, u0
		const std::string name = "Set_SsrTrace_" + base;
		view.ssrTraceSet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_SsrTrace],
			.bindings = { { .buffer = m_perFrameCB }, { .buffer = m_ssrCB }, { .texture = view.depth }, { .texture = view.gbuffer[1] }, { .texture = view.gbuffer[2] },
						  { .texture = view.gbuffer[3] }, { .texture = view.gbuffer[4] }, { .texture = view.hdr }, { .texture = view.ssrColor } },
			.debugName = name.c_str(),
		});
		ok = view.ssrTraceSet.IsValid();
	}
	if (ok)
	{
		const std::string name = "Set_SsrComposite_" + base;
		view.ssrCompositeSet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_SsrComposite],
			.bindings = { { .buffer = m_ssrCB }, { .texture = view.ssrColor } },   // b4, t44
			.debugName = name.c_str(),
		});
		ok = view.ssrCompositeSet.IsValid();
	}
	if (!ok)
	{
		Log::Error("화면 공간 반사 타깃 생성 실패 (%s). 이 뷰는 SSR 없이 그림.", base.c_str());
		DestroySsrTargets(view);
		view.ssrFailed = true;
		return false;
	}
	Log::Info("화면 공간 반사 타깃 생성 (%s, %ux%u)", base.c_str(), view.width, view.height);
	return true;
}

void Renderer::DestroySsrTargets(ViewTarget& view)
{
	if (m_device == nullptr) return;
	for (ResourceSetHandle* set : { &view.ssrTraceSet, &view.ssrCompositeSet })
	{
		if (set->IsValid())
		{
			m_device->DestroyResourceSet(*set);
		}
		*set = ResourceSetHandle{};
	}
	if (view.ssrColor.IsValid())
	{
		m_device->DestroyTexture(view.ssrColor);
	}
	view.ssrColor = TextureHandle{};
}

PipelineHandle Renderer::GetSsrCompositePipeline(bool debug)
{
	PipelineHandle& cached = m_ssrCompositePipelines[debug ? 1 : 0];
	if (cached.IsValid()) return cached;
	// FP16 view.hdr 에 가산 (BuildPassDescs 의 Pass_SsrComposite 블렌드).
	// 디버그 뷰 24 는 덮어써서 진단 색을 그대로 보임. 깊이 없음.
	PipelineStateDesc desc = m_passDesc[Pass_SsrComposite];
	if (debug)
	{
		desc.blend.rt[0] = RenderTargetBlendDesc{};
	}
	desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;
	desc.rtvCount = 1;
	cached = m_device->CreatePipeline(desc);
	return cached;
}

void Renderer::RenderSsr(RHI::CommandList& cmd, ViewTarget& view, bool mainView)
{
	const PostProcessSettings& post = m_postSettings;
	const bool debug = m_settings.debugView == 24;
	const uint32_t steps = static_cast<uint32_t>(std::clamp(post.ssrSteps, 8, 128));
	const float maxRoughness = std::clamp(post.ssrMaxRoughness, 0.05f, 0.6f);

	// b4: 뷰마다 한 번. 상수를 먼저 올리고 셋을 꽂음 (D3D12 루트 CBV 가 새 주소를 가리키도록).
	// 합성도 같은 값을 읽음.
	// 지터 씨앗: TAA 가 켜진 뷰는 프레임마다 바꿔 TAA 가 평균함.
	// 꺼져 있으면 0 — 매 프레임 같은 그림 (스크린샷 비교, 계획 4.5).
	SsrConstants constants = {};
	constants.trace = DirectX::XMFLOAT4(static_cast<float>(steps), std::clamp(post.ssrMaxDistance, 1.0f, 100.0f), std::clamp(post.ssrThickness, 0.02f, 2.0f), maxRoughness);
	constants.fade = DirectX::XMFLOAT4(std::clamp(post.ssrIntensity, 0.0f, 1.0f), std::clamp(post.ssrEdgeFade, 0.0f, 0.5f), 0.6f * maxRoughness, 10.0f);
	const bool taa = TaaActive() || (&view == &m_mainView && m_tsrThisFrame);   // TSR 도 누적함
	constants.jitter = DirectX::XMFLOAT4(taa ? static_cast<float>(view.temporal.frameIndex % 64) : 0.0f, 1.0f, debug ? 1.0f : 0.0f, 0.0f);
	m_device->UpdateBuffer(m_ssrCB, &constants, sizeof(constants));

	// ① 추적: hdr 를 RenderTarget → ShaderResource (컴퓨트가 읽음), ssrColor → UnorderedAccess.
	// 깊이는 DepthRead 그대로 (D3D12 의 DepthRead 는 NON_PIXEL_SHADER_RESOURCE 를 포함),
	// G-buffer 는 라이팅 때부터 ShaderResource.
	{
		GpuProfileScope gpuScope(cmd, "SsrTrace");
		cmd.Barrier(view.hdr, ResourceState::ShaderResource);
		cmd.Barrier(view.ssrColor, ResourceState::UnorderedAccess);
		cmd.SetComputePipeline(GetComputePipeline(ComputePass_SsrTrace));
		cmd.SetComputeResourceSet(kSetSsrTrace, view.ssrTraceSet);
		cmd.Dispatch(DivUp(view.width, 8), DivUp(view.height, 8), 1);
		++m_stats.pipelineSwitches;
	}

	// ② 합성: ssrColor → ShaderResource, hdr → RenderTarget. 디퍼드 라이팅과 같은 프레임·G-buffer 셋 + SSR 셋.
	cmd.Barrier(view.ssrColor, ResourceState::ShaderResource);
	cmd.Barrier(view.hdr, ResourceState::RenderTarget);
	{
		const std::string name = view.dofName + "SsrComposite";
		const RenderPassDesc pass{
			.colors = { { .texture = view.hdr, .load = LoadOp::Load } },
			.colorCount = 1,
			.debugName = name.c_str(),
		};
		GpuProfileScope gpuScope(cmd, "SsrComposite");
		cmd.BeginRenderPass(pass);
		cmd.SetPipelineState(GetSsrCompositePipeline(debug));
		cmd.SetResourceSet(kSetFrame, m_frameSet);          // IBL (프리필터 큐브·BRDF LUT)·b0
		cmd.SetResourceSet(kSetGBuffer, view.gbufferSet);   // t23 깊이, t25~t28, t29 SSAO, t32
		cmd.SetResourceSet(kSetSsr, view.ssrCompositeSet);  // b4, t44
		cmd.Draw(3, 0);
		++m_stats.pipelineSwitches;
		++m_stats.draws;
		m_stats.triangles += 1;
		cmd.EndRenderPass();
	}

	if (mainView)
	{
		m_stats.ssr = true;
		m_stats.ssrSteps = steps;
		m_stats.ssrMaxRoughness = maxRoughness;
	}
}
