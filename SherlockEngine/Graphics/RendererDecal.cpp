#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include "Scene/Scene.h"
#include "Scene/Camera.h"
#include "Scene/GameObject.h"
#include "Scene/Decal.h"
#include "Scene/DecalPool.h"
#include <DirectXCollision.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// 디퍼드 데칼 (Renderer 의 멤버 함수를 파일만 나눠 구현함).
// 설계: docs/features/decal/decal-plan.html.
//
//   Prepare                 PrepareDecals: 켜진 Decal 컴포넌트를 모아 sortOrder 순으로 정렬 (같으면 씬 순서).
//                           데칼마다 상수버퍼 (b3) 를 올리고 텍스처가 바뀌었으면 데칼 셋을 다시 만듦.
//                           씬에서 사라진 데칼의 버퍼·셋은 지움.
//   RenderDeferredScene 1a  RenderDecals: 이 뷰의 절두체 안 데칼 (최대 kMaxDecalsPerView) 을 고름.
//                           보이는 데칼이 있으면 두 경로로 나뉨.
//                           노멀·거칠기 데칼이 없을 때 (2단계 경로):
//                             GB1·GB4 → SRV, 깊이 → DepthRead.
//                             GB0·GB2·GB3 (Load) + 읽기 전용 깊이 패스에서 색 드로우 (데칼마다 상자 하나, 정점 36 개).
//                           있을 때 (3단계 경로):
//                             GB1·GB2 도 SRV 로 바꾸고 DecalCopy (GB1 → 노멀 복사본, GB2.a → 거칠기 복사본) 실행.
//                             GB1·GB2 를 다시 렌더 타깃으로 돌려 GB0·GB2·GB3·GB1 패스에서
//                             색 드로우 다음 노멀·거칠기 드로우 (장면 셋은 복사본을 읽는 셋).
//
// 데칼이 하나도 없거나 보이지 않으면 패스·배리어를 통째로 건너뜀 — 기존 화면과 비트 단위로 같음.
// 포워드 경로 (디퍼드를 끈 프레임, 디버그 뷰 5) 에서는 그리지 않음 (RenderDeferredScene 에서만 부름).

using namespace DirectX;
using namespace RHI;

namespace
{
	constexpr uint32_t kSetDecalScene = 1;   // Pass_Decal 의 셋 순서: 0 프레임, 1 데칼 장면, 2 데칼
	constexpr uint32_t kSetDecal = 2;

	// 정렬 전 후보: 배치 데칼 하나 또는 풀 하나 (풀은 정렬 뒤 칸으로 펼침)
	struct DecalCandidate
	{
		const Decal* decal = nullptr;
		const DecalPool* pool = nullptr;
		const GameObject* owner = nullptr;
		int sortOrder = 0;
	};

	// 상수 (ShaderConstants.h 의 DecalConstants). 행렬은 전치해서 올림. alphaScale = 풀의 페이드 (배치 데칼은 1)
	DecalConstants MakeDecalConstants(const DecalLook& look, const Decal::Box& box, uint32_t referenceWidth, uint32_t referenceHeight, float lodOffsetNormal, float lodOffsetMetallicRoughness, float alphaScale)
	{
		DecalConstants constants{};
		XMStoreFloat4x4(&constants.worldToDecal, XMMatrixTranspose(XMLoadFloat4x4(&box.worldToDecal)));
		const float degToRad = XM_PI / 180.0f;
		const float startAngle = std::clamp(look.angleFadeStart, 0.0f, 90.0f);
		const float endAngle = std::clamp(look.angleFadeEnd, startAngle, 90.0f);
		// 텍셀 하나의 월드 크기 t = min(size.x / (반복.x · 폭), size.z / (반복.y · 높이)) —
		// 기준 텍스처가 없으면 0 (셰이더가 밉 0)
		float texelWorld = 0.0f;
		if (referenceWidth > 0 && referenceHeight > 0)
		{
			const float tileX = (std::max)(std::abs(look.uvTiling.x), 1e-3f);
			const float tileY = (std::max)(std::abs(look.uvTiling.y), 1e-3f);
			texelWorld = (std::min)(box.extent.x / (tileX * static_cast<float>(referenceWidth)), box.extent.z / (tileY * static_cast<float>(referenceHeight)));
		}
		constants.decalToWorld[0] = XMFLOAT4(box.axis[0].x * box.extent.x, box.axis[0].y * box.extent.x, box.axis[0].z * box.extent.x, std::clamp(look.edgeFade, 0.0f, 0.5f));
		constants.decalToWorld[1] = XMFLOAT4(box.axis[1].x * box.extent.y, box.axis[1].y * box.extent.y, box.axis[1].z * box.extent.y, std::cos(startAngle * degToRad));
		constants.decalToWorld[2] = XMFLOAT4(box.axis[2].x * box.extent.z, box.axis[2].y * box.extent.z, box.axis[2].z * box.extent.z, std::cos(endAngle * degToRad));
		constants.decalToWorld[3] = XMFLOAT4(box.center.x, box.center.y, box.center.z, texelWorld);
		constants.color = look.color;
		constants.color.w *= alphaScale;
		// w = 노멀·거칠기 드로우 플래그 (1 = 노멀 — 노멀 텍스처가 있을 때만, 2 = 거칠기)
		const float surfaceFlags = ((look.affectNormal && !look.normalTexture.empty()) ? 1.0f : 0.0f) + (look.affectRoughness ? 2.0f : 0.0f);
		constants.surface = XMFLOAT4(std::clamp(look.metallic, 0.0f, 1.0f), std::clamp(look.roughness, 0.0f, 1.0f), std::clamp(look.normalStrength, 0.0f, 2.0f), surfaceFlags);
		constants.uvTransform = XMFLOAT4(look.uvTiling.x, look.uvTiling.y, look.uvOffset.x, look.uvOffset.y);
		constants.lodOffset = XMFLOAT4(lodOffsetNormal, lodOffsetMetallicRoughness, 0.0f, 0.0f);
		return constants;
	}
}

Renderer::GpuDecal* Renderer::PrepareGpuDecal(const DecalKey& key, const DecalLook& look, const Scene& scene)
{
	GpuDecal& gpu = m_gpuDecals[key];
	gpu.seenFrame = m_decalFrame;
	if (!gpu.constants.IsValid())
	{
		const BufferDesc cbDesc{ .size = sizeof(DecalConstants), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_Constant, .debugName = "CB_Decal" };
		gpu.constants = m_device->CreateBuffer(cbDesc);
		if (!gpu.constants.IsValid())
		{
			Log::Error("데칼 상수버퍼 생성 실패.");
			return nullptr;
		}
	}

	// 텍스처·샘플러. 이름과 텍스처 캐시 세대가 그대로면 이름 → 핸들 조회를 건너뜀 (재질 셋과 같은 방식).
	// 반복·이동이 없으면 Clamp — Wrap 으로 읽으면 가장자리 텍셀이 반대쪽 가장자리와 섞여 상자 경계에 줄이 생김.
	const bool tiled = look.uvTiling.x != 1.0f || look.uvTiling.y != 1.0f || look.uvOffset.x != 0.0f || look.uvOffset.y != 0.0f;
	const SamplerHandle sampler = GetSampler(tiled ? SamplerPreset::LinearWrap : SamplerPreset::LinearClamp);
	const bool namesUnchanged = gpu.set.IsValid() && gpu.textureGeneration == m_textures.GetGeneration() && gpu.boundSampler == sampler && gpu.baseColorName == look.baseColorTexture && gpu.normalName == look.normalTexture && gpu.metallicRoughnessName == look.metallicRoughnessTexture;
	if (!namesUnchanged)
	{
		const TextureHandle baseColor = m_textures.Load2D(look.baseColorTexture, true, &scene);
		const TextureHandle normal = look.normalTexture.empty() ? m_textures.GetFlatNormal() : m_textures.Load2D(look.normalTexture, false, &scene);
		const TextureHandle metallicRoughness = m_textures.Load2D(look.metallicRoughnessTexture, false, &scene);
		if (!gpu.set.IsValid() || gpu.boundBaseColor != baseColor || gpu.boundNormal != normal || gpu.boundMetallicRoughness != metallicRoughness || gpu.boundSampler != sampler)
		{
			m_device->DestroyResourceSet(gpu.set);
			// 순서 = CreateLayouts 의 decalLayout: b3, t0 기본색, t1 노멀, t2 금속성-거칠기, s0
			gpu.set = m_device->CreateResourceSet(ResourceSetDesc{
				.layout = m_layouts[Layout_Decal],
				.bindings = { { .buffer = gpu.constants }, { .texture = baseColor }, { .texture = normal }, { .texture = metallicRoughness }, { .sampler = sampler } },
				.debugName = "Set_Decal",
			});
			gpu.boundBaseColor = baseColor;
			gpu.boundNormal = normal;
			gpu.boundMetallicRoughness = metallicRoughness;
			gpu.boundSampler = sampler;
		}
		gpu.baseColorName = look.baseColorTexture;
		gpu.normalName = look.normalTexture;
		gpu.metallicRoughnessName = look.metallicRoughnessTexture;
		gpu.textureGeneration = m_textures.GetGeneration();

		// 해석적 밉의 기준 텍스처 (계획 3.6): 기본색, 없으면 노멀, 그것도 없으면 금속성-거칠기.
		// 나머지 텍스처는 크기 비로 밉을 보정함
		// (lod_다른 것 = lod_기준 + log2(텍셀_기준 / 텍셀_다른 것), 텍셀 = 상자 길이 / 텍스처 크기라 크기 비의 log2).
		uint32_t sizes[3][2] = {};
		const bool has[3] = {
			!look.baseColorTexture.empty() && m_textures.GetSize2D(look.baseColorTexture, true, sizes[0][0], sizes[0][1]),
			!look.normalTexture.empty() && m_textures.GetSize2D(look.normalTexture, false, sizes[1][0], sizes[1][1]),
			!look.metallicRoughnessTexture.empty() && m_textures.GetSize2D(look.metallicRoughnessTexture, false, sizes[2][0], sizes[2][1]),
		};
		const int reference = has[0] ? 0 : (has[1] ? 1 : (has[2] ? 2 : -1));
		gpu.referenceWidth = reference >= 0 ? sizes[reference][0] : 0;
		gpu.referenceHeight = reference >= 0 ? sizes[reference][1] : 0;
		const auto offsetOf = [&](int index)
		{
			if (reference < 0 || !has[index] || sizes[index][0] == 0) return 0.0f;
			return std::log2(static_cast<float>(sizes[index][0]) / static_cast<float>(gpu.referenceWidth));
		};
		gpu.lodOffsetNormal = offsetOf(1);
		gpu.lodOffsetMetallicRoughness = offsetOf(2);
	}
	return gpu.set.IsValid() ? &gpu : nullptr;
}

void Renderer::PrepareDecals(const Scene& scene)
{
	m_frameDecals.clear();
	m_stats.decals = 0;
	m_stats.decalsDrawn = 0;
	m_stats.decalSurface = false;
	m_stats.runtimeDecals = 0;
	++m_decalFrame;

	if (m_settings.decals)
	{
		static std::vector<DecalCandidate> candidates;
		candidates.clear();
		for (const auto& objectPtr : scene.GetObjects())
		{
			if (const Decal* decal = objectPtr->GetBehaviour<Decal>(); decal != nullptr && decal->enabled)
			{
				candidates.push_back(DecalCandidate{ .decal = decal, .owner = objectPtr.get(), .sortOrder = decal->sortOrder });
			}
			if (const DecalPool* pool = objectPtr->GetBehaviour<DecalPool>(); pool != nullptr && pool->enabled)
			{
				candidates.push_back(DecalCandidate{ .pool = pool, .owner = objectPtr.get(), .sortOrder = pool->sortOrder });
			}
		}
		// 작은 sortOrder 부터 그림 (큰 것이 위).
		// 같으면 씬 순서 그대로 — 거리순이 아니라 카메라가 움직여도 겹친 결과가 바뀌지 않음
		std::stable_sort(candidates.begin(), candidates.end(), [](const DecalCandidate& a, const DecalCandidate& b) { return a.sortOrder < b.sortOrder; });

		const auto pushFrameDecal = [&](const GpuDecal& gpu, const DecalLook& look, const Decal::Box& box, float alphaScale, uint64_t runtimeSerial)
		{
			const DecalConstants constants = MakeDecalConstants(look, box, gpu.referenceWidth, gpu.referenceHeight, gpu.lodOffsetNormal, gpu.lodOffsetMetallicRoughness, alphaScale);
			m_device->UpdateBuffer(gpu.constants, &constants, sizeof(constants));
			FrameDecal frame;
			frame.gpu = &gpu;
			frame.center = box.center;
			frame.extent = XMFLOAT3(box.extent.x * 0.5f, box.extent.y * 0.5f, box.extent.z * 0.5f);
			XMMATRIX rotation = XMMatrixIdentity();
			rotation.r[0] = XMVectorSetW(XMLoadFloat3(&box.axis[0]), 0.0f);
			rotation.r[1] = XMVectorSetW(XMLoadFloat3(&box.axis[1]), 0.0f);
			rotation.r[2] = XMVectorSetW(XMLoadFloat3(&box.axis[2]), 0.0f);
			XMStoreFloat4(&frame.orientation, XMQuaternionRotationMatrix(rotation));
			frame.affectColor = look.affectColor;
			frame.affectSurface = (look.affectNormal && !look.normalTexture.empty()) || look.affectRoughness;
			frame.runtimeSerial = runtimeSerial;
			m_frameDecals.push_back(frame);
		};

		for (const DecalCandidate& candidate : candidates)
		{
			if (candidate.decal != nullptr)
			{
				if (const GpuDecal* gpu = PrepareGpuDecal(DecalKey{ candidate.decal, 0 }, *candidate.decal, scene))
				{
					pushFrameDecal(*gpu, *candidate.decal, candidate.decal->ComputeBox(*candidate.owner), 1.0f, 0);
				}
				continue;
			}
			// 런타임 풀 (계획 6단계): capacity 만큼 칸의 버퍼·셋을 늘 맞춰 둠 —
			// 편집 모드에서 이미 만들어지므로 첫 발에 만들거나 텍스처를 읽지 않음.
			// 살아 있는 칸만 오래된 것부터 (새 자국이 위) 상수를 올리고 그림.
			const DecalPool& pool = *candidate.pool;
			const uint32_t capacity = pool.GetCapacity();
			static std::vector<GpuDecal*> slotGpus;
			slotGpus.assign(capacity, nullptr);
			for (uint32_t slot = 0; slot < capacity; ++slot)
			{
				slotGpus[slot] = PrepareGpuDecal(DecalKey{ &pool, slot }, pool, scene);
			}
			const uint32_t alive = pool.GetAliveCount();
			for (uint32_t i = 0; i < alive; ++i)
			{
				const uint32_t slot = pool.GetAliveSlotIndex(i);
				if (slot >= capacity || slotGpus[slot] == nullptr) continue;   // capacity 를 바꾼 직후 (다음 Spawn·Update 가 칸을 다시 잡음)
				const DecalPool::Slot& data = pool.GetSlot(slot);
				const float fade = pool.GetFade(data);
				if (fade <= 0.0f) continue;
				pushFrameDecal(*slotGpus[slot], pool, data.box, fade, data.serial);
				++m_stats.runtimeDecals;
			}
		}
		m_stats.decals = static_cast<uint32_t>(m_frameDecals.size());
	}

	// 이번 프레임에 보지 못한 데칼 (지워진 컴포넌트·꺼진 설정·줄어든 풀 칸) 의 버퍼·셋을 지움.
	// 꺼진 컴포넌트도 지움 — 다시 켜면 다시 만듦
	for (auto it = m_gpuDecals.begin(); it != m_gpuDecals.end();)
	{
		if (it->second.seenFrame == m_decalFrame)
		{
			++it;
			continue;
		}
		m_device->DestroyResourceSet(it->second.set);
		m_device->DestroyBuffer(it->second.constants);
		it = m_gpuDecals.erase(it);
	}
}

void Renderer::DestroyDecals()
{
	if (m_device == nullptr) return;
	for (auto& [key, gpu] : m_gpuDecals)
	{
		m_device->DestroyResourceSet(gpu.set);
		m_device->DestroyBuffer(gpu.constants);
	}
	m_gpuDecals.clear();
	m_frameDecals.clear();
	m_visibleDecals.clear();
}

PipelineHandle Renderer::GetDecalPipeline(DecalPipelineKind kind)
{
	PipelineHandle& cached = m_decalPipelines[kind];
	if (cached.IsValid()) return cached;
	PipelineStateDesc desc;
	switch (kind)
	{
	case DecalPipeline_Color3:
		// 2단계 경로: 타깃 GB0, GB2, GB3 (PS_DecalColor 의 SV_Target0~2)
		desc = m_passDesc[Pass_Decal];
		desc.rtvFormats[0] = GBufferFormat(0);
		desc.rtvFormats[1] = GBufferFormat(2);
		desc.rtvFormats[2] = GBufferFormat(3);
		desc.rtvCount = 3;
		break;
	case DecalPipeline_Color4:
	case DecalPipeline_Surface:
		// 3단계 경로: 타깃 GB0, GB2, GB3, GB1 —
		// 색 드로우의 SV_Target0~2 가 2단계와 같은 타깃에 가고, GB1 은 노멀 드로우의 SV_Target3
		desc = m_passDesc[kind == DecalPipeline_Color4 ? Pass_Decal : Pass_DecalSurface];
		desc.rtvFormats[0] = GBufferFormat(0);
		desc.rtvFormats[1] = GBufferFormat(2);
		desc.rtvFormats[2] = GBufferFormat(3);
		desc.rtvFormats[3] = GBufferFormat(1);
		desc.rtvCount = 4;
		break;
	default:
		desc = m_passDesc[Pass_DecalCopy];
		desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;
		desc.rtvFormats[1] = Format::R8_UNORM;
		desc.rtvCount = 2;
		break;
	}
	cached = m_device->CreatePipeline(desc);
	return cached;
}

bool Renderer::EnsureDecalCopyTargets(ViewTarget& view)
{
	if (view.decalSceneCopySet.IsValid()) return true;
	if (view.decalCopyFailed) return false;
	const std::string normalName = view.sssName + "_DecalNormalCopy";
	const std::string roughName = view.sssName + "_DecalRoughCopy";
	view.decalNormalCopy = m_device->CreateTexture(TextureDesc{
		.width = view.width,
		.height = view.height,
		.format = Format::R16G16B16A16_FLOAT,
		.mipLevels = 1,
		.bindFlags = TextureBind_RenderTarget | TextureBind_ShaderResource,
		.debugName = normalName.c_str(),
	});
	view.decalRoughCopy = m_device->CreateTexture(TextureDesc{
		.width = view.width,
		.height = view.height,
		.format = Format::R8_UNORM,
		.mipLevels = 1,
		.bindFlags = TextureBind_RenderTarget | TextureBind_ShaderResource,
		.debugName = roughName.c_str(),
	});
	if (view.decalNormalCopy.IsValid() && view.decalRoughCopy.IsValid())
	{
		// 순서 = CreateLayouts: 복사 셋 t26 GB1, t27 GB2.
		// 복사본 장면 셋 t23 깊이, t26 노멀 복사본, t32 GB4, t33 거칠기 복사본
		const std::string copySetName = "Set_DecalCopy_" + view.sssName;
		view.decalCopySet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_DecalCopy],
			.bindings = { { .texture = view.gbuffer[1] }, { .texture = view.gbuffer[2] } },
			.debugName = copySetName.c_str(),
		});
		const std::string sceneSetName = "Set_DecalSceneCopy_" + view.sssName;
		view.decalSceneCopySet = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_DecalScene],
			.bindings = { { .texture = view.depth }, { .texture = view.decalNormalCopy }, { .texture = view.gbuffer[4] }, { .texture = view.decalRoughCopy } },
			.debugName = sceneSetName.c_str(),
		});
	}
	if (!view.decalCopySet.IsValid() || !view.decalSceneCopySet.IsValid())
	{
		Log::Warn("데칼 복사 타깃 생성 실패 (%s, %ux%u). 이 뷰는 노멀·거칠기 데칼 없이 그림.", view.sssName.c_str(), view.width, view.height);
		DestroyDecalCopyTargets(view);
		view.decalCopyFailed = true;
		return false;
	}
	Log::Info("데칼 복사 타깃 생성 (%s, %ux%u)", view.sssName.c_str(), view.width, view.height);
	return true;
}

void Renderer::DestroyDecalCopyTargets(ViewTarget& view)
{
	if (m_device == nullptr) return;
	for (ResourceSetHandle* set : { &view.decalCopySet, &view.decalSceneCopySet })
	{
		if (set->IsValid()) m_device->DestroyResourceSet(*set);
		*set = ResourceSetHandle{};
	}
	for (TextureHandle* texture : { &view.decalNormalCopy, &view.decalRoughCopy })
	{
		if (texture->IsValid()) m_device->DestroyTexture(*texture);
		*texture = TextureHandle{};
	}
}

void Renderer::RenderDecals(CommandList& cmd, ViewTarget& view, const Camera& camera, bool mainView, bool includeRuntime)
{
	if (!m_settings.decals || m_frameDecals.empty() || !view.decalSceneSet.IsValid()) return;

	// 이 뷰의 절두체 안 데칼. 상자를 뷰 공간으로 옮겨 원근 절두체와 비교함. 직교 카메라는 모두 그림.
	m_visibleDecals.clear();
	const bool perspective = camera.IsUsePerspectiveProjection();
	BoundingFrustum frustum;
	if (perspective)
	{
		BoundingFrustum::CreateFromMatrix(frustum, camera.GetProjectionMatrix());   // 뷰 공간
	}
	const XMMATRIX viewMatrix = camera.GetViewMatrix();
	for (uint32_t i = 0; i < static_cast<uint32_t>(m_frameDecals.size()); ++i)
	{
		const FrameDecal& decal = m_frameDecals[i];
		if (!decal.affectColor && !decal.affectSurface) continue;
		if (decal.runtimeSerial != 0 && !includeRuntime) continue;
		if (perspective)
		{
			const BoundingOrientedBox box(decal.center, decal.extent, decal.orientation);
			BoundingOrientedBox viewBox;
			box.Transform(viewBox, viewMatrix);
			if (frustum.Contains(viewBox) == DISJOINT) continue;
		}
		m_visibleDecals.push_back(i);
	}
	if (m_visibleDecals.size() > kMaxDecalsPerView)
	{
		static bool warned = false;
		if (!warned)
		{
			Log::Warn("한 뷰에 보이는 데칼이 %zu 개 — 런타임 풀의 오래된 칸부터 빼고 %u 개만 그림.", m_visibleDecals.size(), kMaxDecalsPerView);
			warned = true;
		}
		// 넘친 수만큼 풀 칸을 생긴 순번이 작은 것 (오래된 자국) 부터 뺌 (계획 6단계).
		// 풀 칸으로 모자라면 목록 뒤 (sortOrder 가 큰 배치 데칼) 를 버림. 남은 것의 그리는 순서는 그대로.
		size_t excess = m_visibleDecals.size() - kMaxDecalsPerView;
		static std::vector<uint64_t> serials;
		serials.clear();
		for (const uint32_t index : m_visibleDecals)
		{
			if (m_frameDecals[index].runtimeSerial != 0) serials.push_back(m_frameDecals[index].runtimeSerial);
		}
		if (!serials.empty())
		{
			const size_t drop = (std::min)(excess, serials.size());
			std::nth_element(serials.begin(), serials.begin() + (drop - 1), serials.end());
			const uint64_t cutoff = serials[drop - 1];   // 순번은 모든 풀에서 서로 다르므로 (DecalPool.cpp) cutoff 이하가 정확히 drop 개
			std::erase_if(m_visibleDecals, [&](uint32_t index) { const uint64_t serial = m_frameDecals[index].runtimeSerial; return serial != 0 && serial <= cutoff; });
			excess -= drop;
		}
		m_visibleDecals.resize(m_visibleDecals.size() - excess);
	}
	if (m_visibleDecals.empty()) return;

	// 노멀·거칠기 데칼이 보이면 3단계 경로 (복사본이 필요). 복사 타깃을 못 만들면 색 드로우만
	bool surface = false;
	for (const uint32_t index : m_visibleDecals)
	{
		surface = surface || m_frameDecals[index].affectSurface;
	}
	surface = surface && EnsureDecalCopyTargets(view);
	const PipelineHandle colorPipeline = GetDecalPipeline(surface ? DecalPipeline_Color4 : DecalPipeline_Color3);
	const PipelineHandle surfacePipeline = surface ? GetDecalPipeline(DecalPipeline_Surface) : PipelineHandle{};
	const PipelineHandle copyPipeline = surface ? GetDecalPipeline(DecalPipeline_Copy) : PipelineHandle{};
	if (!colorPipeline.IsValid() || (surface && (!surfacePipeline.IsValid() || !copyPipeline.IsValid()))) return;

	GpuProfileScope gpuScope(cmd, "Decal");
	// 셰이더가 읽는 GB1 (기하 노멀)·GB4 (셰이딩 모델)·깊이를 읽기 상태로.
	// GB0·GB2·GB3 은 G-buffer 패스에서 이어 렌더 타깃.
	cmd.Barrier(view.gbuffer[1], ResourceState::ShaderResource);
	cmd.Barrier(view.gbuffer[4], ResourceState::ShaderResource);
	cmd.Barrier(view.depth, ResourceState::DepthRead);
	if (surface)
	{
		// ---- 복사: GB1 → 노멀 복사본, GB2.a → 거칠기 복사본 (풀스크린). 그 뒤 GB1·GB2 를 다시 렌더 타깃으로 ----
		GpuProfileScope copyScope(cmd, "DecalCopy");
		cmd.Barrier(view.gbuffer[2], ResourceState::ShaderResource);
		cmd.Barrier(view.decalNormalCopy, ResourceState::RenderTarget);
		cmd.Barrier(view.decalRoughCopy, ResourceState::RenderTarget);
		const RenderPassDesc copyPass{
			.colors = { { .texture = view.decalNormalCopy, .load = LoadOp::DontCare }, { .texture = view.decalRoughCopy, .load = LoadOp::DontCare } },
			.colorCount = 2,
			.debugName = "DecalCopy",
		};
		cmd.BeginRenderPass(copyPass);
		cmd.SetPipelineState(copyPipeline);
		cmd.SetResourceSet(0, view.decalCopySet);
		cmd.Draw(3, 0);   // ScreenVS 가 SV_VertexID 로 화면을 덮는 삼각형을 만듦
		cmd.EndRenderPass();
		++m_stats.pipelineSwitches;
		++m_stats.draws;
		m_stats.triangles += 1;
		cmd.Barrier(view.decalNormalCopy, ResourceState::ShaderResource);
		cmd.Barrier(view.decalRoughCopy, ResourceState::ShaderResource);
		cmd.Barrier(view.gbuffer[1], ResourceState::RenderTarget);
		cmd.Barrier(view.gbuffer[2], ResourceState::RenderTarget);
	}

	// ---- 데칼 패스: 컬러 타깃은 모두 Load (G-buffer 패스의 값 위에 섞음), 깊이는 읽기 전용 ----
	RenderPassDesc pass{
		.colors = {
			{ .texture = view.gbuffer[0], .load = LoadOp::Load, .srgbView = false },
			{ .texture = view.gbuffer[2], .load = LoadOp::Load, .srgbView = false },
			{ .texture = view.gbuffer[3], .load = LoadOp::Load, .srgbView = false },
			{ .texture = view.gbuffer[1], .load = LoadOp::Load, .srgbView = false },
		},
		.colorCount = static_cast<uint8_t>(surface ? 4 : 3),
		.depth = { .texture = view.depth, .load = LoadOp::Load, .readOnly = true },
		.debugName = "Decal",
	};
	cmd.BeginRenderPass(pass);
	cmd.SetStencilRef(0);   // 데칼 제외 비트가 0 인 픽셀만 (PSO 의 Equal, 읽기 마스크 kStencilNoDecal)
	const ResourceSetHandle sceneSet = surface ? view.decalSceneCopySet : view.decalSceneSet;
	// 색 드로우 (sortOrder 순) — 알베도·F0·금속성 블렌딩
	cmd.SetPipelineState(colorPipeline);
	cmd.SetResourceSet(kSetFrame, m_frameSet);          // b0 (이 뷰의 카메라), t24·t43 (젖음)
	cmd.SetResourceSet(kSetDecalScene, sceneSet);       // t23 깊이, t26 GB1 (또는 복사본), t32 GB4, t33
	++m_stats.pipelineSwitches;
	for (const uint32_t index : m_visibleDecals)
	{
		if (!m_frameDecals[index].affectColor) continue;
		cmd.SetResourceSet(kSetDecal, m_frameDecals[index].gpu->set);
		cmd.Draw(36, 0);   // 정점 버퍼 없음 — DecalVS 가 SV_VertexID 로 상자를 만듦
		++m_stats.draws;
		m_stats.triangles += 12;
	}
	// 노멀·거칠기 드로우 (sortOrder 순, 색 드로우가 모두 끝난 뒤) — 복사본과 섞어 덮어씀.
	// 위에 색만 바꾸는 데칼이 와도 아래 데칼의 노멀은 남음
	if (surface)
	{
		cmd.SetPipelineState(surfacePipeline);
		cmd.SetResourceSet(kSetFrame, m_frameSet);
		cmd.SetResourceSet(kSetDecalScene, sceneSet);
		++m_stats.pipelineSwitches;
		for (const uint32_t index : m_visibleDecals)
		{
			if (!m_frameDecals[index].affectSurface) continue;
			cmd.SetResourceSet(kSetDecal, m_frameDecals[index].gpu->set);
			cmd.Draw(36, 0);
			++m_stats.draws;
			m_stats.triangles += 12;
		}
	}
	cmd.EndRenderPass();
	if (mainView)
	{
		m_stats.decalsDrawn = static_cast<uint32_t>(m_visibleDecals.size());
		m_stats.decalSurface = surface;
	}
}
