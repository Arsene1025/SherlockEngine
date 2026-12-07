#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>
#include <string>

using namespace DirectX;   // 이 파일 안에서만

// 피부 SSS (Renderer 의 멤버 함수를 파일만 나눠 구현함). 설계: docs/plan/character-materials-plan.html 3.5·4.5~4.7.
//
//   CreateSssTargets    뷰마다 RGBA16F 타깃 둘 (sssDiffuse = 라이팅이 쓴 피부 확산 조도, sssTemp = 가로 블러 결과) 과 셋 둘
//   UploadSssConstants  b4: 피부 프로필 커널 + 방향·폭. 가로·세로 패스마다 올림 (커널은 표본 수가 바뀔 때만 다시 만듦)
//   RenderSss           sssDiffuse → 가로 → sssTemp → 세로 → hdr 에 × 알베도 가산
// 셰이더: Shaders/DeferredLightingSssPixelShader.hlsl (라이팅 변형), Shaders/SssBlurPixelShader.hlsl.
//
// 디퍼드 프레임에서만 돎 — 피부 확산을 따로 떼어 내는 것이 디퍼드 라이팅 패스라서 (포워드 프레임의 SSS 는 5단계 선택 과제).
// 포워드로 그리는 머리카락·블렌딩은 블러 뒤에 그려져 블러에 섞이지 않음.

namespace
{
	// 피부 확산 프로필 (d'Eon·Luebke 2007, GPU Gems 3 14장): 가우시안 여섯 개의 합. 분산 (mm²) 과 채널별 가중치 (채널마다 합 1).
	// 빨강이 가장 멀리 퍼짐 (큰 분산의 가중치가 큼) — 그림자 경계가 붉게 번지는 이유.
	struct SkinGaussian
	{
		float variance;
		float r, g, b;
	};
	constexpr SkinGaussian kSkinProfile[6] = {
		{ 0.0064f, 0.233f, 0.455f, 0.649f },
		{ 0.0484f, 0.100f, 0.336f, 0.344f },
		{ 0.187f,  0.118f, 0.198f, 0.000f },
		{ 0.567f,  0.113f, 0.007f, 0.007f },
		{ 1.99f,   0.358f, 0.004f, 0.000f },
		{ 7.41f,   0.078f, 0.000f, 0.000f },
	};

	// 1D 프로필 값 (mm). 2D 가우시안을 한 축으로 자른 모양 — 분리형 근사 (Jimenez 2015 도 같은 근사).
	XMFLOAT3 SkinProfile(float r)
	{
		XMFLOAT3 result(0.0f, 0.0f, 0.0f);
		for (const SkinGaussian& g : kSkinProfile)
		{
			const float value = std::exp(-r * r / (2.0f * g.variance)) / std::sqrt(2.0f * XM_PI * g.variance);
			result.x += g.r * value;
			result.y += g.g * value;
			result.z += g.b * value;
		}
		return result;
	}

	// 블러 폭이 이보다 크게 바뀌는 깊이 차 (m) 이면 표본을 가운데 값으로 (follow-surface). 1 / 이 값이 셰이더의 배율.
	constexpr float kSssFollowDepth = 0.01f;
}

bool Renderer::CreateSssTargets(ViewTarget& view, const std::string& base)
{
	const char* suffixes[2] = { "_SssDiffuse", "_SssTemp" };
	TextureHandle* targets[2] = { &view.sssDiffuse, &view.sssTemp };
	for (uint32_t i = 0; i < 2; ++i)
	{
		const std::string name = base + suffixes[i];
		*targets[i] = m_device->CreateTexture(TextureDesc{
			.width = view.width,
			.height = view.height,
			.format = Format::R16G16B16A16_FLOAT,   // 조도. R11G11B10 은 피부에서 최대 4 LSB 차이가 나서 (가수 5~6 비트) FP16 으로
			.mipLevels = 1,
			.bindFlags = TextureBind_RenderTarget | TextureBind_ShaderResource,
			.debugName = name.c_str(),
		});
		if (!targets[i]->IsValid())
		{
			Log::Error("SSS 타깃 생성 실패 (%s). 이 뷰는 SSS 없이 그림.", name.c_str());
			DestroySssTargets(view);
			return false;
		}
	}

	// 두 셋은 t13 만 다름: 가로 = sssDiffuse, 세로 = sssTemp. 순서 = CreateLayouts 의 sssLayout: b0, b4, t13, t23, t25, t32.
	const auto makeSet = [&](TextureHandle input, const char* suffix)
	{
		const std::string name = "Set" + std::string(suffix) + "_" + base;
		return m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_Sss],
			.bindings = { { .buffer = m_perFrameCB }, { .buffer = m_sssCB }, { .texture = input }, { .texture = view.depth }, { .texture = view.gbuffer[0] }, { .texture = view.gbuffer[4] } },
			.debugName = name.c_str(),
		});
	};
	view.sssSetH = makeSet(view.sssDiffuse, "_SssH");
	view.sssSetV = makeSet(view.sssTemp, "_SssV");
	if (!view.sssSetH.IsValid() || !view.sssSetV.IsValid())
	{
		Log::Error("SSS 셋 생성 실패 (%s). 이 뷰는 SSS 없이 그림.", base.c_str());
		DestroySssTargets(view);
		return false;
	}
	return true;
}

void Renderer::DestroySssTargets(ViewTarget& view)
{
	if (m_device == nullptr) return;
	for (ResourceSetHandle* set : { &view.sssSetH, &view.sssSetV })
	{
		if (set->IsValid())
		{
			m_device->DestroyResourceSet(*set);
		}
		*set = ResourceSetHandle{};
	}
	for (TextureHandle* texture : { &view.sssDiffuse, &view.sssTemp })
	{
		if (texture->IsValid())
		{
			m_device->DestroyTexture(*texture);
		}
		*texture = TextureHandle{};
	}
}

void Renderer::UploadSssConstants(bool vertical)
{
	const uint32_t sampleCount = static_cast<uint32_t>(std::clamp(m_settings.sssSamples, 5, static_cast<int>(kMaxSssSamples))) | 1u;   // 홀수 (가운데 + 양쪽 같은 수)

	// 커널: 오프셋 ±kRange mm 를 표본 수만큼, 가운데가 촘촘하도록 제곱 분포 (Jimenez 2015 와 같은 배치). 가중치 = 프로필 × 표본이
	// 맡는 구간 폭, 채널마다 합 1 로 정규화 (밝기를 바꾸지 않고 퍼뜨리기만 함). 가운데 표본을 [0] 으로 옮김 (셰이더가 먼저 곱함).
	if (m_sssKernel.size() != sampleCount)
	{
		constexpr float kRange = 6.0f;   // mm. 가장 넓은 가우시안 (σ ≈ 2.7 mm) 의 약 2σ
		std::vector<float> offsets(sampleCount);
		for (uint32_t i = 0; i < sampleCount; ++i)
		{
			const float t = 2.0f * static_cast<float>(i) / static_cast<float>(sampleCount - 1) - 1.0f;   // −1 .. 1
			offsets[i] = kRange * t * std::fabs(t);
		}
		m_sssKernel.assign(sampleCount, XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f));
		XMFLOAT3 sum(0.0f, 0.0f, 0.0f);
		for (uint32_t i = 0; i < sampleCount; ++i)
		{
			const float left = i > 0 ? offsets[i] - offsets[i - 1] : 0.0f;
			const float right = i + 1 < sampleCount ? offsets[i + 1] - offsets[i] : 0.0f;
			const float area = 0.5f * (left + right);
			const XMFLOAT3 p = SkinProfile(offsets[i]);
			m_sssKernel[i] = XMFLOAT4(p.x * area, p.y * area, p.z * area, offsets[i]);
			sum.x += m_sssKernel[i].x;
			sum.y += m_sssKernel[i].y;
			sum.z += m_sssKernel[i].z;
		}
		for (XMFLOAT4& k : m_sssKernel)
		{
			k.x /= sum.x;
			k.y /= sum.y;
			k.z /= sum.z;
		}
		std::rotate(m_sssKernel.begin(), m_sssKernel.begin() + sampleCount / 2, m_sssKernel.begin() + sampleCount / 2 + 1);   // 가운데를 [0] 으로
	}

	SssConstants constants = {};
	std::copy(m_sssKernel.begin(), m_sssKernel.end(), constants.kernel);
	constants.params = XMFLOAT4(vertical ? 0.0f : 1.0f, vertical ? 1.0f : 0.0f, 0.001f * (std::max)(m_settings.sssWidth, 0.0f), static_cast<float>(sampleCount));
	constants.params2 = XMFLOAT4(vertical ? 1.0f : 0.0f, 1.0f / kSssFollowDepth, 0.0f, 0.0f);
	m_device->UpdateBuffer(m_sssCB, &constants, sizeof(constants));
}

bool Renderer::UseSss(const ViewTarget& view)
{
	if (!m_settings.sss || !view.HasSss() || !m_drawListHasSkin) return false;
	if (m_settings.debugView != 0 && m_settings.debugView != 20) return false;
	return GetSssPipeline(Pass_DeferredLightSss).IsValid() && GetSssPipeline(Pass_SssBlurH).IsValid() && GetSssPipeline(Pass_SssBlurV).IsValid();
}

void Renderer::RenderSss(RHI::CommandList& cmd, ViewTarget& view)
{
	const auto fullscreen = [&](TextureHandle target, ResourceSetHandle set, PassId passId, LoadOp load, const char* name)
	{
		cmd.Barrier(target, ResourceState::RenderTarget);
		const RenderPassDesc pass{
			.colors = { { .texture = target, .load = load } },
			.colorCount = 1,
			.debugName = name,
		};
		cmd.BeginRenderPass(pass);
		cmd.SetPipelineState(GetSssPipeline(passId));
		cmd.SetResourceSet(kSetSss, set);
		cmd.Draw(3, 0);
		++m_stats.pipelineSwitches;
		++m_stats.draws;
		m_stats.triangles += 1;
		cmd.EndRenderPass();
	};
	cmd.Barrier(view.sssDiffuse, ResourceState::ShaderResource);
	UploadSssConstants(false);
	fullscreen(view.sssTemp, view.sssSetH, Pass_SssBlurH, LoadOp::DontCare, "SssBlurH");   // 모든 픽셀을 덮어씀
	cmd.Barrier(view.sssTemp, ResourceState::ShaderResource);
	UploadSssConstants(true);
	fullscreen(view.hdr, view.sssSetV, Pass_SssBlurV, LoadOp::Load, "SssBlurV");           // hdr 에 가산
}

PipelineHandle Renderer::GetSssPipeline(PassId pass)
{
	const uint32_t index = pass == Pass_DeferredLightSss ? 0u : (pass == Pass_SssBlurH ? 1u : 2u);
	PipelineHandle& cached = m_sssPipelines[index];
	if (cached.IsValid()) return cached;
	PipelineStateDesc desc = m_passDesc[pass];
	if (pass == Pass_DeferredLightSss)
	{
		desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;   // hdr
		desc.rtvFormats[1] = Format::R16G16B16A16_FLOAT;   // sssDiffuse
		desc.rtvCount = 2;
	}
	else
	{
		desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;   // sssTemp / hdr
		desc.rtvCount = 1;
	}
	cached = m_device->CreatePipeline(desc);
	return cached;
}
