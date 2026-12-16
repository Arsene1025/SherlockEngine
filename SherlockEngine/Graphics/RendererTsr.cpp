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
#include <cmath>
#include <string>

using namespace DirectX;   // 이 파일 안에서만

// TSR 식 시간 누적·업스케일 (Renderer 의 멤버 함수를 파일만 나눠 구현함).
// 설계: docs/features/tsr/tsr-plan.html, 기록: tsr-record.html.
//
// 메인 뷰가 TSR 경로인 프레임 (TsrWanted: TAA 켬 + taaMode 1, 또는 렌더 스케일 < 1. 디버그 뷰는 아님):
//   - m_mainView 는 렌더 크기 (출력 × renderScale) 로 그림. color (씬 뷰 텍스처) 만 출력 크기임.
//   - 효과 패스 (파티클·비·궤적) 직전에 hdr 를 불투명 사본으로 뜸 (CopyOpaqueForTsr, 반응 마스크용).
//   - RunTsr: 준비 CS (렌더 크기) → 누적 CS (출력 크기) → m_mainPost.hdr.
//     렌더 스케일 < 1 이면 출력 크기 깊이 PS 도 돎.
//   - 그 뒤 b0 를 출력 크기·지터 없음으로 다시 올리고 m_mainPost 에 후처리 (옛 TAA 는 건너뜀) → 톤·외곽선·캔버스.
// TSR 경로가 아닌 프레임은 옛 경로 그대로임 (TAA 끔이면 이 기능 전과 비트 단위로 같음).

namespace
{
	uint32_t DivUp(uint32_t value, uint32_t divisor)
	{
		return (value + divisor - 1) / divisor;
	}

	uint32_t ScaledSize(uint32_t size, float scale)
	{
		return (std::max)(1u, static_cast<uint32_t>(std::lround(static_cast<double>(size) * scale)));
	}
}

bool Renderer::TemporalActive() const
{
	return TaaActive() || m_tsrThisFrame;
}

bool Renderer::TsrWanted() const
{
	if (m_settings.debugView != 0 || m_tsr.failed) return false;
	return (m_postSettings.taaEnabled && m_postSettings.taaMode == 1) || m_settings.renderScale < 0.999f;
}

float Renderer::EffectiveRenderScale() const
{
	return TsrWanted() ? std::clamp(m_settings.renderScale, 0.25f, 1.0f) : 1.0f;
}

void Renderer::GetMainOutputSize(uint32_t& width, uint32_t& height) const
{
	width = IsOffscreen() ? m_sceneWidth : m_outputWidth;
	height = IsOffscreen() ? m_sceneHeight : m_outputHeight;
}

void Renderer::UpdateMainRenderScale()
{
	uint32_t outputWidth = 0, outputHeight = 0;
	GetMainOutputSize(outputWidth, outputHeight);
	if (m_device == nullptr || outputWidth == 0 || outputHeight == 0) return;
	const float scale = EffectiveRenderScale();
	const uint32_t width = ScaledSize(outputWidth, scale);
	const uint32_t height = ScaledSize(outputHeight, scale);
	m_mainRenderScale = scale;
	if (m_mainView.IsValid() && m_mainView.width == width && m_mainView.height == height) return;

	// 메인 뷰를 렌더 크기로 다시 만듦 (색 텍스처는 출력 크기). TSR 셋·출력 뷰가 옛 텍스처를 가리키므로 같이 지움.
	DestroyTsrTargets();
	const bool offscreen = IsOffscreen();
	if (!CreateViewTarget(m_mainView, width, height, offscreen, offscreen ? "SceneView" : "Game", outputWidth, outputHeight))
	{
		Log::Error("메인 뷰를 렌더 크기 %ux%u 로 만들지 못함 (출력 %ux%u).", width, height, outputWidth, outputHeight);
		return;
	}
	Log::Info("메인 뷰 렌더 크기 %ux%u (출력 %ux%u, 배율 %.3f)", width, height, outputWidth, outputHeight, scale);
}

bool Renderer::EnsureTsrTargets()
{
	TsrTargets& t = m_tsr;
	if (t.failed || m_device == nullptr || !m_mainView.IsValid()) return false;
	uint32_t outputWidth = 0, outputHeight = 0;
	GetMainOutputSize(outputWidth, outputHeight);
	const uint32_t renderWidth = m_mainView.width;
	const uint32_t renderHeight = m_mainView.height;
	if (t.accumulateSet[1].IsValid() && t.renderWidth == renderWidth && t.renderHeight == renderHeight && t.outputWidth == outputWidth &&
		t.outputHeight == outputHeight && t.sourceHdr == m_mainView.hdr && m_mainPost.hdr.IsValid() && t.targetHdr == m_mainPost.hdr)
	{
		return true;
	}
	DestroyTsrTargets();

	const auto fail = [&](const char* what)
	{
		Log::Error("TSR 타깃 생성 실패 (%s, 렌더 %ux%u → 출력 %ux%u). 옛 경로로 그림.", what, renderWidth, renderHeight, outputWidth, outputHeight);
		DestroyTsrTargets();
		t.failed = true;
		return false;
	};
	if (!GetComputePipeline(ComputePass_TsrPrepare).IsValid() || !GetComputePipeline(ComputePass_TsrAccumulate).IsValid()) return fail("컴퓨트 PSO");
	const bool upscale = renderWidth != outputWidth || renderHeight != outputHeight;
	if (upscale && !m_tsrDepthPipeline.IsValid())
	{
		m_tsrDepthPipeline = m_device->CreatePipeline(m_passDesc[Pass_TsrDepth]);
		if (!m_tsrDepthPipeline.IsValid()) return fail("깊이 PSO");
	}

	const auto texture = [&](uint32_t w, uint32_t h, Format format, uint8_t bind, const std::string& name)
	{
		return m_device->CreateTexture(TextureDesc{ .width = w, .height = h, .format = format, .mipLevels = 1, .bindFlags = bind, .debugName = name.c_str() });
	};
	const uint8_t computeBind = TextureBind_ShaderResource | TextureBind_UnorderedAccess;

	// ---- 출력 뷰 (m_mainPost): 후처리가 도는 출력 크기 hdr·깊이·셋 ----
	ViewTarget& post = m_mainPost;
	post = ViewTarget{};
	post.tsrOutput = true;
	post.dofName = "ScenePost";
	post.width = outputWidth;
	post.height = outputHeight;
	post.hdr = texture(outputWidth, outputHeight, Format::R16G16B16A16_FLOAT, TextureBind_RenderTarget | computeBind, "ScenePost_HDR");
	if (!post.hdr.IsValid()) return fail("출력 hdr");
	post.hdrSet = CreatePostSet(post.hdr, "Set_Post_ScenePost");
	if (upscale)
	{
		post.depth = texture(outputWidth, outputHeight, Format::D24_UNORM_S8_UINT, TextureBind_DepthStencil | TextureBind_ShaderResource, "ScenePost_Depth");
	}
	else
	{
		post.depth = m_mainView.depth;   // 배율 1: 렌더 깊이가 곧 출력 크기
		post.borrowedDepth = true;
	}
	if (!post.depth.IsValid() || !post.hdrSet.IsValid()) return fail("출력 깊이");
	post.particleDepthSet = m_device->CreateResourceSet(ResourceSetDesc{
		.layout = m_layouts[Layout_ParticleDepth], .bindings = { { .texture = post.depth } }, .debugName = "Set_ParticleDepth_ScenePost" });
	// 시간 셋 (모션 블러): t13 = 출력 hdr, t23 = 출력 깊이, t7 = 렌더 크기 속도
	// (빌림 — LoadVelocityPixels 가 UV 로 읽음)
	post.velocity = m_mainView.velocity;
	post.temporalSet = CreateTemporalSet(post, post.hdr, m_textures.GetWhite(), "Set_Temporal_ScenePost");
	post.velocity = TextureHandle{};
	if (!post.particleDepthSet.IsValid() || !post.temporalSet.IsValid()) return fail("출력 셋");

	// ---- TSR 텍스처 ----
	for (uint32_t i = 0; i < 2; ++i)
	{
		t.history[i] = texture(outputWidth, outputHeight, Format::R16G16B16A16_FLOAT, computeBind, "TsrHistory" + std::to_string(i));
		t.meta[i] = texture(outputWidth, outputHeight, Format::R16G16B16A16_FLOAT, computeBind, "TsrMeta" + std::to_string(i));
		t.reconDepth[i] = texture(renderWidth, renderHeight, Format::R32_UINT, computeBind, "TsrReconDepth" + std::to_string(i));
		if (!t.history[i].IsValid() || !t.meta[i].IsValid() || !t.reconDepth[i].IsValid()) return fail("히스토리·메타·재구성 깊이");
	}
	t.lockLuma = texture(renderWidth, renderHeight, Format::R16_FLOAT, computeBind, "TsrLockLuma");
	t.coarseLuma = texture(DivUp(renderWidth, 8), DivUp(renderHeight, 8), Format::R16_FLOAT, computeBind, "TsrCoarseLuma");
	t.reactive = texture(renderWidth, renderHeight, Format::R8_UNORM, computeBind, "TsrReactive");
	t.opaque = texture(renderWidth, renderHeight, Format::R16G16B16A16_FLOAT, TextureBind_RenderTarget | TextureBind_ShaderResource, "TsrOpaque");
	if (!t.lockLuma.IsValid() || !t.coarseLuma.IsValid() || !t.reactive.IsValid() || !t.opaque.IsValid()) return fail("밝기·반응");

	// ---- 셋 (순서 = CreateLayouts 의 Layout_Tsr* 슬롯 순서) ----
	const SamplerHandle linearClamp = GetSampler(SamplerPreset::LinearClamp);
	for (uint32_t i = 0; i < 2; ++i)
	{
		t.prepareSet[i] = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_TsrPrepare],
			.bindings = { { .buffer = m_perFrameCB }, { .buffer = m_tsrCB }, { .texture = m_mainView.hdr }, { .texture = m_mainView.depth }, { .texture = m_mainView.velocity },
						  { .texture = t.opaque }, { .texture = t.reconDepth[i] }, { .texture = t.reconDepth[i ^ 1u] }, { .texture = t.lockLuma },
						  { .texture = t.coarseLuma }, { .texture = t.reactive } },
			.debugName = i == 0 ? "Set_TsrPrepare0" : "Set_TsrPrepare1",
		});
		t.accumulateSet[i] = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_TsrAccumulate],
			.bindings = { { .buffer = m_perFrameCB }, { .buffer = m_tsrCB }, { .texture = m_mainView.hdr }, { .texture = m_mainView.depth }, { .texture = m_mainView.velocity },
						  { .texture = t.history[i ^ 1u] }, { .texture = t.meta[i ^ 1u] }, { .texture = t.reconDepth[i] }, { .texture = t.lockLuma },
						  { .texture = t.coarseLuma }, { .texture = t.reactive }, { .sampler = linearClamp },
						  { .texture = t.history[i] }, { .texture = t.meta[i] }, { .texture = post.hdr } },
			.debugName = i == 0 ? "Set_TsrAccumulate0" : "Set_TsrAccumulate1",
		});
		if (!t.prepareSet[i].IsValid() || !t.accumulateSet[i].IsValid()) return fail("셋");
	}
	if (upscale)
	{
		t.depthSet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_TsrDepth], .bindings = { { .buffer = m_tsrCB }, { .texture = m_mainView.depth } }, .debugName = "Set_TsrDepth" });
		if (!t.depthSet.IsValid()) return fail("깊이 셋");
	}

	t.renderWidth = renderWidth;
	t.renderHeight = renderHeight;
	t.outputWidth = outputWidth;
	t.outputHeight = outputHeight;
	t.sourceHdr = m_mainView.hdr;
	t.targetHdr = post.hdr;
	t.current = 0;
	t.historyValid = false;
	t.ranLastFrame = false;
	Log::Info("TSR 타깃 생성: 렌더 %ux%u → 출력 %ux%u (히스토리·메타 RGBA16F × 2, 재구성 깊이 R32_UINT × 2)", renderWidth, renderHeight, outputWidth, outputHeight);
	return true;
}

void Renderer::DestroyPostView()
{
	ViewTarget& post = m_mainPost;
	if (m_device != nullptr)
	{
		DestroyDofTargets(post);   // 피사계 심도 셋이 출력 깊이·hdr·post.temp 를 가리킴
		for (ResourceSetHandle* set : { &post.hdrSet, &post.temporalSet, &post.particleDepthSet })
		{
			if (set->IsValid())
			{
				m_device->DestroyResourceSet(*set);
			}
		}
		if (post.hdr.IsValid())
		{
			m_device->DestroyTexture(post.hdr);
		}
		if (post.depth.IsValid() && !post.borrowedDepth)
		{
			m_device->DestroyTexture(post.depth);
		}
	}
	DestroyPostScratch(post.post);
	post = ViewTarget{};
}

void Renderer::DestroyTsrTargets()
{
	TsrTargets& t = m_tsr;
	if (m_device != nullptr)
	{
		for (uint32_t i = 0; i < 2; ++i)
		{
			for (ResourceSetHandle* set : { &t.prepareSet[i], &t.accumulateSet[i] })
			{
				if (set->IsValid())
				{
					m_device->DestroyResourceSet(*set);
				}
			}
			for (TextureHandle* texture : { &t.history[i], &t.meta[i], &t.reconDepth[i] })
			{
				if (texture->IsValid())
				{
					m_device->DestroyTexture(*texture);
				}
			}
		}
		if (t.depthSet.IsValid())
		{
			m_device->DestroyResourceSet(t.depthSet);
		}
		for (TextureHandle* texture : { &t.lockLuma, &t.coarseLuma, &t.reactive, &t.opaque })
		{
			if (texture->IsValid())
			{
				m_device->DestroyTexture(*texture);
			}
		}
	}
	DestroyPostView();
	const bool failed = t.failed;
	t = TsrTargets{};
	t.failed = failed;
}

void Renderer::CopyOpaqueForTsr(RHI::CommandList& cmd, ViewTarget& view)
{
	if (!m_tsr.opaque.IsValid() || !view.hdrSet.IsValid()) return;
	GpuProfileScope gpuScope(cmd, "TsrOpaqueCopy");
	// 후처리 셋은 t20 블러 가중치를 꽂음 — 프레임 첫 후처리 전이라 상태를 맞춤 (Render 가 후처리 전에 다시 둠)
	cmd.Barrier(m_blurWeights, ResourceState::ShaderResource);
	cmd.Barrier(view.hdr, ResourceState::ShaderResource);
	const float w = static_cast<float>(view.width);
	const float h = static_cast<float>(view.height);
	PostParamsConstants params = {};
	params.pass = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);   // PostPixelShader 모드 0: 복사
	params.view = XMFLOAT4(w, h, w, h);
	UploadPostParams(params);
	RenderPostPass(cmd, PostPassDesc{
							.pipeline = GetPostPipeline(false),
							.input = view.hdrSet,
							.output = m_tsr.opaque,
							.outputAfter = ResourceState::ShaderResource,
							.load = LoadOp::DontCare,
							.debugName = "TsrOpaqueCopy",
						});
	cmd.Barrier(view.hdr, ResourceState::RenderTarget);   // 효과 패스가 이어서 그림
	m_tsr.opaqueCopied = true;
}

void Renderer::RunTsr(RHI::CommandList& cmd)
{
	TsrTargets& t = m_tsr;
	ViewTarget& source = m_mainView;
	ViewTarget& post = m_mainPost;
	const uint32_t current = t.current;
	const bool historyValid = t.historyValid && t.ranLastFrame && source.temporal.historyValid;
	const PostProcessSettings& settings = m_postSettings;

	// 측정용 (--lightning-pre-taa=1): 번개를 누적 앞 (렌더 크기 hdr) 에 그림. b0 는 아직 메인 뷰 (렌더 크기, 지터)
	if (!m_activeLightningKeys.empty() && m_settings.debugView == 0 && m_settings.lightningPreTaa)
	{
		GpuProfileScope gpuScope(cmd, "Lightning");
		DrawLightning(cmd, source);
	}

	TsrConstants constants = {};
	const float rw = static_cast<float>(t.renderWidth);
	const float rh = static_cast<float>(t.renderHeight);
	constants.size = XMFLOAT4(rw, rh, static_cast<float>(t.outputWidth), static_cast<float>(t.outputHeight));
	constants.jitter = XMFLOAT4(m_mainJitterX * 0.5f * rw, -m_mainJitterY * 0.5f * rh, static_cast<float>(m_mainJitterPhases), historyValid ? 1.0f : 0.0f);
	if (settings.taaVelocityFeedback)
	{
		constants.feedback = XMFLOAT4(std::clamp(settings.taaFeedbackStill, 0.02f, 1.0f), std::clamp(settings.taaFeedbackSpeed, 0.1f, 256.0f),
									  std::clamp(settings.taaFeedbackMoving, 0.02f, 1.0f), 0.0f);
	}
	else
	{
		constants.feedback = XMFLOAT4(std::clamp(settings.taaFeedback, 0.02f, 1.0f), 0.0f, 0.0f, 0.0f);
	}
	constants.feedback.w = settings.taaFlickerDetection ? 1.0f : 0.0f;
	constants.options = XMFLOAT4(m_settings.tsrLock ? 1.0f : 0.0f, m_settings.tsrDepthClip ? 1.0f : 0.0f,
								 t.opaqueCopied ? (std::max)(m_settings.tsrReactive, 0.0f) : 0.0f, static_cast<float>(std::clamp(m_settings.tsrDebug, 0, 4)));
	constants.extra = XMFLOAT4(m_environment.exposure, std::clamp(settings.taaFilterWidth, 0.0f, 4.0f), std::clamp(settings.taaFilterMinBlend, 0.0f, 1.0f),
							   settings.taaFlickerDetection ? std::clamp(settings.taaFlickerGammaMax, 1.0f, 16.0f) : 1.0f);
	m_device->UpdateBuffer(m_tsrCB, &constants, sizeof(constants));

	// ① 준비 (렌더 크기)
	{
		GpuProfileScope gpuScope(cmd, "TsrPrepare");
		cmd.Barrier(source.hdr, ResourceState::ShaderResource);
		cmd.Barrier(source.depth, ResourceState::DepthRead);
		cmd.Barrier(source.velocity, ResourceState::ShaderResource);
		cmd.Barrier(t.opaque, ResourceState::ShaderResource);
		for (TextureHandle texture : { t.reconDepth[0], t.reconDepth[1], t.lockLuma, t.coarseLuma, t.reactive })
		{
			cmd.Barrier(texture, ResourceState::UnorderedAccess);
		}
		cmd.SetComputePipeline(GetComputePipeline(ComputePass_TsrPrepare));
		cmd.SetComputeResourceSet(kSetTsr, t.prepareSet[current]);
		cmd.Dispatch(DivUp(t.renderWidth, 8), DivUp(t.renderHeight, 8), 1);
		++m_stats.pipelineSwitches;
	}

	// ② 누적 (출력 크기)
	{
		GpuProfileScope gpuScope(cmd, "TsrAccumulate");
		for (TextureHandle texture : { t.reconDepth[current], t.lockLuma, t.coarseLuma, t.reactive, t.history[current ^ 1u], t.meta[current ^ 1u] })
		{
			cmd.Barrier(texture, ResourceState::ShaderResource);
		}
		for (TextureHandle texture : { t.history[current], t.meta[current], post.hdr })
		{
			cmd.Barrier(texture, ResourceState::UnorderedAccess);
		}
		cmd.SetComputePipeline(GetComputePipeline(ComputePass_TsrAccumulate));
		cmd.SetComputeResourceSet(kSetTsr, t.accumulateSet[current]);
		cmd.Dispatch(DivUp(t.outputWidth, 8), DivUp(t.outputHeight, 8), 1);
		++m_stats.pipelineSwitches;
		for (TextureHandle texture : { t.history[current], t.meta[current], post.hdr })
		{
			cmd.Barrier(texture, ResourceState::ShaderResource);
		}
	}

	// ③ 출력 크기 깊이 (배율 < 1). 배율 1 이면 렌더 깊이를 그대로 빌려 씀
	if (!post.borrowedDepth && t.depthSet.IsValid())
	{
		GpuProfileScope gpuScope(cmd, "TsrDepth");
		cmd.Barrier(post.depth, ResourceState::DepthWrite);
		const RenderPassDesc pass{
			.colorCount = 0,
			.depth = { .texture = post.depth, .load = LoadOp::Clear, .clearDepth = 1.0f, .clearStencil = 0 },
			.viewport = { .x = 0.0f, .y = 0.0f, .width = static_cast<float>(t.outputWidth), .height = static_cast<float>(t.outputHeight) },
			.debugName = "TsrDepth",
		};
		cmd.BeginRenderPass(pass);
		cmd.SetPipelineState(m_tsrDepthPipeline);
		cmd.SetResourceSet(kSetTsr, t.depthSet);
		cmd.Draw(3, 0);
		cmd.EndRenderPass();
		++m_stats.pipelineSwitches;
		++m_stats.draws;
		cmd.Barrier(post.depth, ResourceState::DepthRead);
	}

	if (m_postCapture)
	{
		CapturePostStage(cmd, PostStage_Taa, "TSR", post.hdrSet, t.outputWidth, t.outputHeight, true);
	}
	t.current = current ^ 1u;
	t.historyValid = true;
	t.ranLastFrame = true;
	t.opaqueCopied = false;
	source.temporal.historyValid = true;
}

SamplerHandle Renderer::GetMaterialSampler(SamplerPreset preset)
{
	const uint32_t index = static_cast<uint32_t>(preset);
	if (m_materialMipBias == 0.0f || index >= kSamplerPresetCount || m_device == nullptr) return GetSampler(preset);
	const int32_t biasKey = static_cast<int32_t>(std::lround(m_materialMipBias * 100.0f));
	const uint32_t key = index * 100000u + static_cast<uint32_t>(biasKey + 50000);
	const auto found = m_biasedSamplers.find(key);
	if (found != m_biasedSamplers.end()) return found->second;
	SamplerDesc desc = PresetSamplerDesc(index);
	desc.mipLodBias = static_cast<float>(biasKey) / 100.0f;
	desc.debugName = "Sampler_MaterialBiased";
	const SamplerHandle sampler = m_device->CreateSampler(desc);
	if (!sampler.IsValid()) return GetSampler(preset);
	m_biasedSamplers.emplace(key, sampler);
	Log::Info("재질 샘플러 밉 바이어스 %.2f (프리셋 %u)", desc.mipLodBias, index);
	return sampler;
}
