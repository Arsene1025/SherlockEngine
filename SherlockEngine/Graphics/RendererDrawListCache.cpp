#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "Graphics/ShaderConstants.h"
#include "Graphics/Mesh.h"
#include "Scene/Scene.h"
#include "Scene/Highlight.h"
#include "Scene/Dissolve.h"
#include "Scene/Ocean.h"
#include "Core/RenderRevision.h"
#include "Core/Log.h"
#include <algorithm>
#include <cstring>

// 그리기 목록 캐시 (docs/features/draw-list-cache/draw-list-cache-plan.html).
//
// 예전에는 BuildDrawList 가 매 프레임 씬의 모든 오브젝트를 처음부터 다시 훑어
// m_objects·m_drawList·m_farItems 를 새로 만들었음 — 풀 1만 개 씬에서 약 1.6 ms.
// 움직이지 않는 풀도 움직이는 것과 같은 비용이 듦.
// 여기서는 목록을 프레임 사이에 들고 있다가:
//
//   자세 바뀜 (위치·회전·스케일, 부모의 이동, 강조 색·디졸브 진행도·스키닝 팔레트)
//     → 그 오브젝트의 m_objects 칸만 다시 계산. 정렬 키(PSO·재질·메시·범위)가 그대로라 m_drawList 는 손대지 않음.
//   구조 바뀜 (추가·삭제, 부모·메시·재질 교체, 컴포넌트, 재질의 PSO 필드, 거울 뒤집힘, 렌더 설정, 외곽선 대상…)
//     → RebuildDrawList (예전 BuildDrawList 그대로) 가 전부 다시 만듦. 이 경로가 유일한 정답.
//
// 바뀜을 아는 방법: Transform 은 바뀜 번호 (Core/RenderRevision.h), 구조는 전역 구조 번호.
// 알림을 걸 수 없는 public 필드 (재질 값, Highlight·Dissolve·Ocean·ParticleEmitter 값, Behaviour::enabled) 는
// 재질 단위·컴포넌트가 있는 오브젝트 단위로 매 프레임 확인함.
// 검증: --verify-draw-list-cache=1 이 같은 프레임에 두 경로를 모두 돌려 비트 단위로 비교함.

using namespace DirectX;

namespace
{
	// ReuseDrawList 가 캐시를 쓰지 못한 이유 (m_stats.drawListRebuildReason).
	// 순서 = DrawListCache::reasonCounts 의 칸.
	constexpr const char* kDrawListReasons[] = { "off", "invalid", "scene", "structure", "settings", "rain", "outline", "material", "mirror", "component", "ocean", "dissolve" };

	// Renderer.cpp 의 ResolveInherited 와 같은 규칙 (켜진 첫 컴포넌트, 없으면 물려받은 것).
	template <typename T>
	const T* FindEnabledOr(const GameObject& object, const T* inherited)
	{
		for (const auto& behaviour : object.GetBehaviours())
		{
			const T* own = dynamic_cast<const T*>(behaviour.get());
			if (own != nullptr && own->enabled) return own;
		}
		return inherited;
	}
}

void Renderer::BuildDrawList(const Scene& scene)
{
	// b13 PrevSkin 도 b7 처럼 오브젝트 셋에 항상 묶임 —
	// 스키닝 드로우가 없는 프레임에도 한 번 씀 (D3D12 Dynamic CB 규칙)
	XMStoreFloat4x4(&m_skinScratch[0], XMMatrixIdentity());
	m_device->UpdateBuffer(m_prevSkinCB, m_skinScratch.data(), static_cast<uint32_t>(sizeof(XMFLOAT4X4)));
	// b7 Skin 은 오브젝트 셋에 항상 묶여 있음.
	// D3D12 의 Dynamic 상수버퍼는 프레임마다 한 번은 써야 하므로
	// (안 쓰면 ApplyBindings 가 에러를 한 번 남기고 옛 링 조각이나 빈 루트 CBV 로 그대로 그림)
	// 스키닝 드로우가 없는 프레임에도 단위행렬 하나로 채워 둠. 스키닝 드로우는 그리기 직전에 다시 씀.
	XMStoreFloat4x4(&m_skinScratch[0], XMMatrixIdentity());
	m_device->UpdateBuffer(m_skinCB, m_skinScratch.data(), static_cast<uint32_t>(sizeof(XMFLOAT4X4)));

	m_stats.drawListReused = false;
	m_stats.drawListTouched = 0;
	m_stats.drawListRebuildReason = "";
	if (m_settings.drawListCache && m_settings.verifyDrawListCache && m_drawCache.valid)
	{
		VerifyDrawListCache(scene);   // 캐시 경로의 결과가 남음 (m_stats 도 그 경로의 것)
	}
	else if (!ReuseDrawList(scene))
	{
		RebuildDrawList(scene);
	}
	// 집계
	if (m_stats.drawListReused)
	{
		++m_drawCache.reusedFrames;
	}
	else
	{
		for (size_t i = 0; i < std::size(kDrawListReasons); ++i)
		{
			if (std::strcmp(kDrawListReasons[i], m_stats.drawListRebuildReason) == 0)
			{
				++m_drawCache.reasonCounts[i];
			}
		}
	}
}

std::string Renderer::GetDrawListCacheSummary() const
{
	std::string text = "reused=" + std::to_string(m_drawCache.reusedFrames);
	for (size_t i = 0; i < std::size(kDrawListReasons); ++i)
	{
		if (m_drawCache.reasonCounts[i] != 0)
		{
			text += std::string(" ") + kDrawListReasons[i] + "=" + std::to_string(m_drawCache.reasonCounts[i]);
		}
	}
	return text;
}

bool Renderer::ReuseDrawList(const Scene& scene)
{
	DrawListCache& cache = m_drawCache;
	const char*& reason = m_stats.drawListRebuildReason;
	if (!m_settings.drawListCache) { reason = "off"; return false; }
	if (!cache.valid) { reason = "invalid"; return false; }
	if (cache.scene != &scene) { reason = "scene"; return false; }
	if (cache.structure != RenderRevision::GetStructure()) { reason = "structure"; return false; }
	if (cache.wireframe != m_settings.wireframe || cache.cullBack != m_settings.cullBack || cache.meshLod != m_settings.meshLod || cache.lodFade != m_settings.lodFade ||
		cache.hairDeferred != m_settings.hairDeferred)
	{
		reason = "settings";
		return false;
	}
	if (cache.rain != m_frameRain.active) { reason = "rain"; return false; }   // 비 차폐 PSO 를 만들지 여부
	if (cache.outlineIds != m_outlineIds) { reason = "outline"; return false; }

	// ---- 1. 확인 (m_objects·m_drawList 는 바꾸지 않음 — 실패하면 그대로 둔 채 다시 만들기로 감) ----
	// 재질: 재질마다 PSO·플래그를 가르는 필드와 GPU 재질이 지난번과 같은지 확인함.
	// GetOrCreateGpuMaterial 은 재질마다 이번 프레임 상수도 올림
	// (D3D12 Dynamic CB 는 매 프레임 써야 함 — 다시 만들 때는 fillItem 이 하던 일).
	// 텍스처가 바뀌었으면 셋도 여기서 다시 만듦 (GpuMaterial 주소는 그대로).
	for (const DrawCacheMaterial& entry : cache.materials)
	{
		if (MaterialStructureKey(*entry.material) != entry.key || GetOrCreateGpuMaterial(*entry.material, &scene) != entry.gpu)
		{
			reason = "material";
			return false;
		}
	}
	// 칸: 부모 → 자식 순서라 앞에서부터 돌면 부모의 이번 월드가 먼저 정해짐.
	// 이 단계에서 칸의 stamp·world 를 이번 값으로 바꾸지만, 실패해서 다시 만들면 칸을 모두 새로 만드므로 상관없음
	// (m_objects 는 아직 지난 프레임 그대로 — 속도 버퍼 동기화가 읽음).
	cache.touched.clear();
	bool oceanTaken = false;
	const size_t nodeCount = cache.nodes.size();
	for (size_t i = 0; i < nodeCount; ++i)
	{
		DrawCacheNode& node = cache.nodes[i];
		const Transform& transform = node.object->GetTransform();
		const bool parentMoved = node.parent >= 0 && cache.nodes[node.parent].moved;
		node.moved = parentMoved || transform.GetStamp() != node.stamp;
		if (node.moved)
		{
			// 다시 만들 때와 같은 곱셈 (자식 로컬 × 부모 월드) → 같은 비트
			const XMMATRIX local = transform.GetLocalMatrix();
			const XMMATRIX world = node.parent >= 0 ? local * XMLoadFloat4x4(&cache.nodes[node.parent].world) : local;
			node.stamp = transform.GetStamp();
			XMStoreFloat4x4(&node.world, world);
			if (node.objectIndex >= 0 && (XMVectorGetX(XMMatrixDeterminant(world)) < 0.0f) != node.mirrored)
			{
				reason = "mirror";   // 감기 순서가 PSO 키에 있음
				return false;
			}
		}
		if (node.hasBehaviours)
		{
			// 컴포넌트의 enabled·추가는 알림이 없으므로 매 프레임 다시 찾음. 부모 칸의 값은 이미 확인을 통과한 이번 값.
			const Highlight* inheritedHighlight = node.parent >= 0 ? cache.nodes[node.parent].highlight : nullptr;
			const Dissolve* inheritedDissolve = node.parent >= 0 ? cache.nodes[node.parent].dissolve : nullptr;
			if (FindEnabledOr<Highlight>(*node.object, inheritedHighlight) != node.highlight || FindEnabledOr<Dissolve>(*node.object, inheritedDissolve) != node.dissolve)
			{
				reason = "component";   // 인스턴싱 가능 여부가 바뀜
				return false;
			}
			// 바다: 씬의 첫 번째 켜진 바다만 (CollectOcean). 스키닝 메시는 바다로 그리지 않음.
			if (node.objectIndex >= 0 && !node.skinned)
			{
				const bool ocean = !oceanTaken && FindEnabledOr<Ocean>(*node.object, nullptr) != nullptr;
				oceanTaken = oceanTaken || ocean;
				if (ocean != node.ocean)
				{
					reason = "ocean";
					return false;
				}
			}
		}
		if (node.dissolve != nullptr && node.objectIndex >= 0 && (std::clamp(node.dissolve->amount, 0.0f, 1.0f) > 0.0f) != node.dissolving)
		{
			reason = "dissolve";   // 진행도가 0 을 넘나들면 그림자가 알파 테스트 PSO 로 바뀜
			return false;
		}
		if (node.perFrame || (node.moved && node.objectIndex >= 0))
		{
			cache.touched.push_back(static_cast<uint32_t>(i));
		}
	}

	// ---- 2. 반영 ----
	// 속도 버퍼: 표는 스키닝 오브젝트만 씀 (팔레트). 나머지는 칸이 지난 월드를 직접 들고 있음 — 움직였으면 바뀌기 전 값, 아니면 이번 값.
	// 정적인 오브젝트는 표에 쓰지 않으므로 표가 낡음 → 다음 RebuildDrawList 가 먼저 채움 (motionStale). EndFrame(정리)은 부르지 않음.
	m_motionCurrent ^= 1u;
	m_motionPalettes[m_motionCurrent].clear();
	m_motionTable.BeginFrame();
	m_frameEmitters.clear();
	m_frameTrails.clear();
	m_frameLightning.clear();
	m_frameOcean.active = false;
	// 지난 프레임에 움직였고 이번에 멈춘 칸: 지난 값 = 이번 값 (속도 0). 이번에 다시 계산하는 칸은 아래에서 덮어씀.
	for (const uint32_t i : cache.lastTouched)
	{
		const DrawCacheNode& node = cache.nodes[i];
		if (node.objectIndex >= 0)
		{
			ObjectData& slot = m_objects[node.objectIndex];
			slot.prevWorld = slot.world;
		}
	}
	for (const uint32_t i : cache.touched)
	{
		const DrawCacheNode& node = cache.nodes[i];
		const XMMATRIX world = XMLoadFloat4x4(&node.world);
		if (node.hasBehaviours)
		{
			CollectEmitter(*node.object, world);   // 컴포넌트가 없는 오브젝트는 이미터가 아님
			CollectTrail(*node.object, world);     // 검 궤적 (같은 규칙)
			CollectLightning(*node.object, world); // 낙뢰 (같은 규칙)
		}
		if (node.objectIndex < 0) continue;
		ObjectData& slot = m_objects[node.objectIndex];
		ObjectData data;
		ComputeObjectPose(data, *node.object, *node.mesh, world, node.highlight, node.dissolve);
		data.outlined = slot.outlined;   // 외곽선 대상 목록·계층이 그대로이므로 같음
		if (node.ocean && CollectOcean(*node.object, world))
		{
			data.sphere.w += Ocean::MaxDisplacement(m_frameOcean.waves, m_frameOcean.waveCount);
		}
		if (data.skinned)
		{
			ExchangeMotion(data, node.id);
		}
		else
		{
			data.prevWorld = node.moved ? slot.world : data.world;
		}
		slot = data;
	}
	cache.lastTouched.swap(cache.touched);
	cache.motionStale = true;
	m_stats.drawListReused = true;
	m_stats.drawListTouched = static_cast<uint32_t>(cache.lastTouched.size());
	return true;
}

void Renderer::VerifyDrawListCache(const Scene& scene)
{
	// 같은 프레임에 두 경로를 모두 돌려 비교함. 먼저 지금 상태(캐시·속도 버퍼 표·목록)를 떠 두고
	// RebuildDrawList 로 정답을 만든 뒤, 상태를 되돌려 ReuseDrawList 를 돌림.
	// 남는 것은 캐시 경로의 결과 (캐시가 여러 프레임 이어지는 경우를 시험하려고).
	MotionTable savedMotion = m_motionTable;
	std::vector<XMFLOAT4X4> savedPalettes[2] = { m_motionPalettes[0], m_motionPalettes[1] };
	const uint32_t savedCurrent = m_motionCurrent;
	DrawListCache savedCache = m_drawCache;
	std::vector<ObjectData> savedObjects = m_objects;
	std::vector<DrawItem> savedDrawList = m_drawList;
	std::vector<DrawItem> savedFarItems = m_farItems;

	RebuildDrawList(scene);
	std::vector<ObjectData> refObjects;
	std::vector<DrawItem> refDrawList;
	std::vector<DrawItem> refFarItems;
	refObjects.swap(m_objects);
	refDrawList.swap(m_drawList);
	refFarItems.swap(m_farItems);
	const std::vector<FrameEmitter> refEmitters = m_frameEmitters;
	const std::vector<FrameTrail> refTrails = m_frameTrails;
	const std::vector<FrameLightning> refLightning = m_frameLightning;
	const FrameOcean refOcean = m_frameOcean;
	const bool refValid = m_drawCache.valid;
	const uint64_t rebuildCounter = m_drawCache.rebuilds;   // 되돌리지 않음 — GpuMaterial::cacheBuild 표식이 이 번호를 씀

	m_motionTable = std::move(savedMotion);
	m_motionPalettes[0] = std::move(savedPalettes[0]);
	m_motionPalettes[1] = std::move(savedPalettes[1]);
	m_motionCurrent = savedCurrent;
	m_drawCache = std::move(savedCache);
	m_drawCache.rebuilds = rebuildCounter;
	m_objects = std::move(savedObjects);
	m_drawList = std::move(savedDrawList);
	m_farItems = std::move(savedFarItems);

	if (!ReuseDrawList(scene))
	{
		RebuildDrawList(scene);   // 구조가 바뀐 프레임 — 비교할 것이 없음
		return;
	}
	if (!refValid)
	{
		return;   // 정답 쪽이 캐시할 수 없는 상태 (자원 생성 실패 등) — 비교하지 않음
	}

	// ---- 비교 ----
	const auto same = [](const auto& a, const auto& b) { return std::memcmp(&a, &b, sizeof(a)) == 0; };
	const auto sameObject = [&](const ObjectData& a, const ObjectData& b)
	{
		return same(a.world, b.world) && same(a.worldInvTranspose, b.worldInvTranspose) && same(a.sphere, b.sphere) && a.skinPalette == b.skinPalette &&
			   a.skinned == b.skinned && same(a.prevWorld, b.prevWorld) && a.prevPaletteOffset == b.prevPaletteOffset && a.prevPaletteCount == b.prevPaletteCount &&
			   same(a.highlightTint, b.highlightTint) && same(a.highlightFlash, b.highlightFlash) && same(a.highlightRim, b.highlightRim) &&
			   same(a.dissolveEdge, b.dissolveEdge) && a.outlined == b.outlined;
	};
	const auto sameItem = [](const DrawItem& a, const DrawItem& b)
	{
		return a.pipeline == b.pipeline && a.shadowPipeline == b.shadowPipeline && a.occluderPipeline == b.occluderPipeline && a.shadowAlpha == b.shadowAlpha &&
			   a.material == b.material && a.mesh == b.mesh && a.gpuMaterial == b.gpuMaterial && a.gpuMesh == b.gpuMesh && a.gbufferPipeline == b.gbufferPipeline &&
			   a.deferred == b.deferred && a.blended == b.blended && a.object == b.object && a.indexStart == b.indexStart && a.indexCount == b.indexCount &&
			   a.instanceable == b.instanceable && a.mirrored == b.mirrored && a.farFirst == b.farFirst && a.farCount == b.farCount && a.lod == b.lod &&
			   a.lodLead == b.lodLead && a.lodFade == b.lodFade && a.lodFarPasses == b.lodFarPasses;
	};
	size_t objectDiffs = 0, itemDiffs = 0, farDiffs = 0, emitterDiffs = 0, trailDiffs = 0, lightningDiffs = 0;
	size_t firstObject = SIZE_MAX;
	if (refObjects.size() != m_objects.size())
	{
		objectDiffs = (std::max)(refObjects.size(), m_objects.size());
	}
	else
	{
		for (size_t i = 0; i < m_objects.size(); ++i)
		{
			if (!sameObject(refObjects[i], m_objects[i]))
			{
				firstObject = (std::min)(firstObject, i);
				++objectDiffs;
			}
		}
	}
	if (refDrawList.size() != m_drawList.size())
	{
		itemDiffs = (std::max)(refDrawList.size(), m_drawList.size());
	}
	else
	{
		for (size_t i = 0; i < m_drawList.size(); ++i)
		{
			itemDiffs += sameItem(refDrawList[i], m_drawList[i]) ? 0 : 1;
		}
	}
	if (refFarItems.size() != m_farItems.size())
	{
		farDiffs = (std::max)(refFarItems.size(), m_farItems.size());
	}
	else
	{
		for (size_t i = 0; i < m_farItems.size(); ++i)
		{
			farDiffs += sameItem(refFarItems[i], m_farItems[i]) ? 0 : 1;
		}
	}
	if (refEmitters.size() != m_frameEmitters.size())
	{
		emitterDiffs = (std::max)(refEmitters.size(), m_frameEmitters.size());
	}
	else
	{
		for (size_t i = 0; i < m_frameEmitters.size(); ++i)
		{
			const FrameEmitter& a = refEmitters[i];
			const FrameEmitter& b = m_frameEmitters[i];
			emitterDiffs += (a.key == b.key && a.emitter == b.emitter && same(a.position, b.position) && same(a.direction, b.direction)) ? 0 : 1;
		}
	}
	if (refTrails.size() != m_frameTrails.size())
	{
		trailDiffs = (std::max)(refTrails.size(), m_frameTrails.size());
	}
	else
	{
		for (size_t i = 0; i < m_frameTrails.size(); ++i)
		{
			const FrameTrail& a = refTrails[i];
			const FrameTrail& b = m_frameTrails[i];
			trailDiffs += (a.key == b.key && a.trail == b.trail && same(a.a, b.a) && same(a.b, b.b)) ? 0 : 1;
		}
	}
	if (refLightning.size() != m_frameLightning.size())
	{
		lightningDiffs = (std::max)(refLightning.size(), m_frameLightning.size());
	}
	else
	{
		for (size_t i = 0; i < m_frameLightning.size(); ++i)
		{
			const FrameLightning& a = refLightning[i];
			const FrameLightning& b = m_frameLightning[i];
			lightningDiffs += (a.key == b.key && a.lightning == b.lightning && same(a.target, b.target)) ? 0 : 1;
		}
	}
	bool oceanSame = refOcean.active == m_frameOcean.active;
	if (oceanSame && refOcean.active)
	{
		oceanSame = refOcean.objectId == m_frameOcean.objectId && refOcean.waveCount == m_frameOcean.waveCount && same(refOcean.origin, m_frameOcean.origin) &&
					refOcean.fadeStart == m_frameOcean.fadeStart && refOcean.fadeEnd == m_frameOcean.fadeEnd &&
					std::memcmp(refOcean.waves, m_frameOcean.waves, sizeof(OceanWave) * static_cast<size_t>(refOcean.waveCount)) == 0;
	}

	++m_drawCache.verifyFrames;
	const bool mismatch = objectDiffs != 0 || itemDiffs != 0 || farDiffs != 0 || emitterDiffs != 0 || trailDiffs != 0 || lightningDiffs != 0 || !oceanSame;
	if (mismatch)
	{
		++m_drawCache.verifyMismatchFrames;
		if (m_drawCache.verifyMismatchFrames <= 5)
		{
			Log::Error("그리기 목록 캐시 검증: 다름 (프레임 %llu) objects %zu/%zu items %zu far %zu emitters %zu trails %zu lightning %zu ocean %s, 이번에 다시 계산한 칸 %u",
					   static_cast<unsigned long long>(m_drawCache.verifyFrames), objectDiffs, m_objects.size(), itemDiffs, farDiffs, emitterDiffs, trailDiffs, lightningDiffs, oceanSame ? "같음" : "다름",
					   m_stats.drawListTouched);
			if (firstObject != SIZE_MAX)
			{
				const ObjectData& a = refObjects[firstObject];
				const ObjectData& b = m_objects[firstObject];
				Log::Error("  첫 오브젝트 %zu: world %d invT %d sphere %d prevWorld %d palette %d highlight %d dissolve %d outlined %d", firstObject,
						   same(a.world, b.world) ? 1 : 0, same(a.worldInvTranspose, b.worldInvTranspose) ? 1 : 0, same(a.sphere, b.sphere) ? 1 : 0,
						   same(a.prevWorld, b.prevWorld) ? 1 : 0, (a.prevPaletteOffset == b.prevPaletteOffset && a.prevPaletteCount == b.prevPaletteCount) ? 1 : 0,
						   (same(a.highlightTint, b.highlightTint) && same(a.highlightFlash, b.highlightFlash) && same(a.highlightRim, b.highlightRim)) ? 1 : 0,
						   same(a.dissolveEdge, b.dissolveEdge) ? 1 : 0, a.outlined == b.outlined ? 1 : 0);
			}
		}
	}
	if (m_drawCache.verifyFrames % 500 == 0)
	{
		Log::Info("그리기 목록 캐시 검증: %llu 프레임 비교, 다른 프레임 %llu", static_cast<unsigned long long>(m_drawCache.verifyFrames),
				  static_cast<unsigned long long>(m_drawCache.verifyMismatchFrames));
	}
}
