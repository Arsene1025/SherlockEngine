#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "Graphics/ShaderConstants.h"
#include "Scene/GameObject.h"
#include "Scene/TrailRenderer.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>

// 검 궤적 (Renderer 의 멤버 함수를 파일만 나눠 구현함).
// 설계: docs/features/sword-trail/sword-trail-plan.html.
//
// 프레임 안에서 궤적이 지나는 길:
//   BuildDrawList → CollectTrail      TrailRenderer 를 찾아 칼날 두 점(start·end)을 월드로 옮겨 m_frameTrails 에 담음.
//                                     상태를 바꾸지 않음 — 그리기 목록 캐시 검증(--verify-draw-list-cache)이
//                                     한 프레임에 두 번 불러도 같은 결과.
//   UpdateTrails (업로드 구간)        프레임에 한 번. 효과 시간(m_effectDt, 파티클과 같은 값)을
//                                     궤적 시계에 더하고, 궤적마다:
//                                     ① 원본 단면 기록 (emitting 일 때만, minDistance 넘게 움직였으면)
//                                     ② 수명이 지난 단면 버림
//                                     ③ 원본 단면 사이를 centripetal Catmull-Rom 으로 메워
//                                     그리기용 단면 배열을 만들어 올림.
//   씬 패스 두 번째 (깊이 읽기 전용)  DrawTrails: 파티클 앞. 정점 버퍼 없이 Draw((단면 수 − 1) × 6) —
//                                     TrailVS 가 SV_VertexID 로 단면을 읽음.
//
// 띠 끊기: emitting 이 꺼졌다 켜진 첫 프레임(새 스윙)과 한 프레임에 breakDistance 넘게 뛴 경우(순간이동).
// 그 단면에 "새 띠 시작" 표시를 하고, 셰이더는 그 단면으로 들어오는 구간을 그리지 않음
// (나이에 음수 부호, ShaderConstants.h 의 TrailSection).

using namespace DirectX;

namespace
{
	constexpr uint64_t kTrailsPerObject = 16;     // 키 = 오브젝트 ID × 16 + 순번 (이미터와 같은 규칙)
	constexpr uint32_t kMaxSubdivisions = 64;     // 원본 단면 사이 하나를 이보다 잘게 나누지 않음
	constexpr double kTrailTimeWrap = 1000.0;     // 셰이더에 넘기는 궤적 시계를 감는 주기 (초) — float 정밀도
	constexpr float kStripSeedRange = 64.0f;      // 띠 씨앗 범위 (줄무늬 좌표에 더함)

	float Distance(const XMFLOAT3& p, const XMFLOAT3& q)
	{
		const float x = p.x - q.x, y = p.y - q.y, z = p.z - q.z;
		return std::sqrt(x * x + y * y + z * z);
	}

	// centripetal Catmull-Rom (Barry–Goldman 피라미드). p1 → p2 구간의 u (0..1) 위치.
	// 매듭 간격 = 거리^0.5 — 간격이 고르지 않은 단면(빠른 스윙 뒤 느린 끝)에서 균일 매듭보다 고리·넘침이 적음.
	// 거리가 0 이면 아주 작은 값으로 (0 나누기 방지).
	XMVECTOR CatmullRom(FXMVECTOR p0, FXMVECTOR p1, FXMVECTOR p2, GXMVECTOR p3, float u)
	{
		const auto knot = [](FXMVECTOR a, FXMVECTOR b) { return (std::max)(std::sqrt(XMVectorGetX(XMVector3Length(b - a))), 1e-4f); };
		const float t0 = 0.0f;
		const float t1 = t0 + knot(p0, p1);
		const float t2 = t1 + knot(p1, p2);
		const float t3 = t2 + knot(p2, p3);
		const float t = t1 + (t2 - t1) * u;
		const XMVECTOR a1 = p0 * ((t1 - t) / (t1 - t0)) + p1 * ((t - t0) / (t1 - t0));
		const XMVECTOR a2 = p1 * ((t2 - t) / (t2 - t1)) + p2 * ((t - t1) / (t2 - t1));
		const XMVECTOR a3 = p2 * ((t3 - t) / (t3 - t2)) + p3 * ((t - t2) / (t3 - t2));
		const XMVECTOR b1 = a1 * ((t2 - t) / (t2 - t0)) + a2 * ((t - t0) / (t2 - t0));
		const XMVECTOR b2 = a2 * ((t3 - t) / (t3 - t1)) + a3 * ((t - t1) / (t3 - t1));
		return b1 * ((t2 - t) / (t2 - t1)) + b2 * ((t - t1) / (t2 - t1));
	}
}

void Renderer::CollectTrail(const GameObject& object, const XMMATRIX& world)
{
	if (!m_settings.trails) return;   // 끄면 모으지 않음 → UpdateTrails 가 상태를 지움 (이 기능 전과 같은 화면)
	uint64_t index = 0;
	for (const auto& behaviour : object.GetBehaviours())
	{
		const TrailRenderer* trail = dynamic_cast<const TrailRenderer*>(behaviour.get());
		if (trail == nullptr) continue;
		const uint64_t key = object.GetId() * kTrailsPerObject + (std::min)(index++, kTrailsPerObject - 1);
		if (!trail->enabled) continue;   // 꺼진 궤적은 기록째 지움 (남은 면을 천천히 없애려면 emitting 을 끔)

		FrameTrail frame;
		frame.key = key;
		frame.trail = trail;
		XMStoreFloat3(&frame.a, XMVector3TransformCoord(XMLoadFloat3(&trail->start), world));
		XMStoreFloat3(&frame.b, XMVector3TransformCoord(XMLoadFloat3(&trail->end), world));
		m_frameTrails.push_back(frame);
	}
}

void Renderer::UpdateTrails()
{
	m_activeTrailKeys.clear();
	m_trailTime += m_effectDt;   // 파티클과 같은 dt (--particle-step 이면 고정 → 스크린샷이 실행마다 같음)
	const double now = m_trailTime;

	for (const FrameTrail& frame : m_frameTrails)
	{
		const TrailRenderer& tr = *frame.trail;
		TrailState& s = m_trails[frame.key];
		if (s.lastSeenFrame == m_frameNumber) continue;   // 같은 키가 두 번 (오브젝트 ID 중복) — 첫 것만
		s.lastSeenFrame = m_frameNumber;

		const float lifetime = (std::max)(tr.lifetime, 0.01f);
		const float minDistance = (std::max)(tr.minDistance, 0.0f);
		const float breakDistance = (std::max)(tr.breakDistance, 0.01f);

		// ---- ① 기록 ----
		if (tr.emitting)
		{
			bool newStrip = !s.wasEmitting || s.samples.empty();
			bool record = newStrip;
			if (!newStrip)
			{
				const TrailSample& last = s.samples.back();
				const float jump = (std::max)(Distance(frame.a, last.a), Distance(frame.b, last.b));
				if (jump > breakDistance)
				{
					newStrip = record = true;   // 순간이동: 앞 띠와 잇지 않음
				}
				else
				{
					record = jump > minDistance;
				}
			}
			if (newStrip)
			{
				s.stripStart = now;
				s.stripSeed = std::fmod(static_cast<float>(++s.stripCounter) * 7.31f, kStripSeedRange);
			}
			if (record)
			{
				TrailSample sample;
				sample.a = frame.a;
				sample.b = frame.b;
				sample.time = now;
				sample.birth = static_cast<float>(now - s.stripStart) + s.stripSeed;
				sample.startsStrip = newStrip;
				s.samples.push_back(sample);
			}
		}
		s.wasEmitting = tr.emitting;

		// ---- ② 수명 ----
		// 맨 앞 단면은 다음 단면까지 수명이 지났을 때 버림 — 수명이 막 지난 단면 하나를 남겨 두어야 마지막 구간이 페이드 0 까지
		// 이어짐 (바로 버리면 끝이 툭 잘림). 다음 단면이 새 띠의 시작이거나 혼자면 자기 수명만 봄.
		while (!s.samples.empty())
		{
			const bool expired = now - s.samples[0].time >= lifetime;
			const bool nextExpiredOrBreak = s.samples.size() == 1 || s.samples[1].startsStrip || now - s.samples[1].time >= lifetime;
			if (!(expired && nextExpiredOrBreak)) break;
			s.samples.erase(s.samples.begin());
		}

		// ---- ③ 보간 ----
		const float subdivLength = (std::max)(tr.subdivLength, 0.001f);
		std::vector<TrailSection>& out = m_trailScratch;
		out.clear();
		const auto emit = [&](FXMVECTOR a, FXMVECTOR b, double time, float birth, bool startsStrip)
		{
			TrailSection section;
			XMStoreFloat3(&section.a, a);
			XMStoreFloat3(&section.b, b);
			const float age = (std::max)(static_cast<float>(now - time), 0.0f);
			section.age = startsStrip ? -(age + 1.0f) : age;
			section.birth = birth;
			out.push_back(section);
		};
		const size_t n = s.samples.size();
		for (size_t i = 0; i < n; ++i)
		{
			const TrailSample& cur = s.samples[i];
			const bool curStarts = i == 0 || cur.startsStrip;
			const bool hasNext = i + 1 < n && !s.samples[i + 1].startsStrip;
			if (!hasNext)
			{
				// 띠의 마지막 단면 (혼자인 단면이면 시작 표시 — 앞뒤 어느 구간도 그리지 않음)
				emit(XMLoadFloat3(&cur.a), XMLoadFloat3(&cur.b), cur.time, cur.birth, curStarts);
				continue;
			}
			const TrailSample& next = s.samples[i + 1];
			const XMVECTOR a1 = XMLoadFloat3(&cur.a), b1 = XMLoadFloat3(&cur.b);
			const XMVECTOR a2 = XMLoadFloat3(&next.a), b2 = XMLoadFloat3(&next.b);
			// 이웃 점: 같은 띠 안에 있으면 그 단면, 없으면 반대쪽으로 뻗은 점 (끝 접선 외삽)
			XMVECTOR a0 = a1 * 2.0f - a2, b0 = b1 * 2.0f - b2;
			if (!curStarts)
			{
				a0 = XMLoadFloat3(&s.samples[i - 1].a);
				b0 = XMLoadFloat3(&s.samples[i - 1].b);
			}
			XMVECTOR a3 = a2 * 2.0f - a1, b3 = b2 * 2.0f - b1;
			if (i + 2 < n && !s.samples[i + 2].startsStrip)
			{
				a3 = XMLoadFloat3(&s.samples[i + 2].a);
				b3 = XMLoadFloat3(&s.samples[i + 2].b);
			}
			const float span = (std::max)(Distance(cur.a, next.a), Distance(cur.b, next.b));
			const uint32_t steps = std::clamp(static_cast<uint32_t>(std::ceil(span / subdivLength)), 1u, kMaxSubdivisions);
			for (uint32_t k = 0; k < steps; ++k)
			{
				const float u = static_cast<float>(k) / static_cast<float>(steps);
				const double time = cur.time + (next.time - cur.time) * u;
				const float birth = cur.birth + (next.birth - cur.birth) * u;
				if (k == 0)
				{
					emit(a1, b1, time, birth, curStarts);
				}
				else
				{
					emit(CatmullRom(a0, a1, a2, a3, u), CatmullRom(b0, b1, b2, b3, u), time, birth, false);
				}
			}
		}

		const uint32_t capacity = static_cast<uint32_t>(std::clamp(tr.maxSections, 2, TrailRenderer::kMaxSectionsLimit));
		if (out.size() > capacity)
		{
			out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(out.size() - capacity));   // 오래된 것부터 버림
		}
		s.sectionCount = 0;
		if (out.size() < 2) continue;   // 구간이 없음 (멈춰 있거나 막 시작함) — 그리지 않으므로 올리지도 않음

		// ---- GPU 버퍼·셋 (처음이거나 크기가 바뀌면 새로 만듦. 옛 것은 D3D12 에서 지연 해제) ----
		if (s.capacity != capacity || !s.sections.IsValid())
		{
			m_device->DestroyResourceSet(s.set);
			m_device->DestroyBuffer(s.sections);
			s.set = {};
			s.sections = {};
			if (!s.constants.IsValid())
			{
				s.constants = m_device->CreateBuffer(BufferDesc{ .size = sizeof(TrailConstants), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_Constant, .debugName = "CB_Trail" });
			}
			s.sections = m_device->CreateBuffer(BufferDesc{ .size = capacity * static_cast<uint32_t>(sizeof(TrailSection)), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_ShaderResource, .stride = sizeof(TrailSection), .debugName = "SB_TrailSections" });
			if (s.constants.IsValid() && s.sections.IsValid())
			{
				s.set = m_device->CreateResourceSet(ResourceSetDesc{
					.layout = m_layouts[Layout_Trail],
					.bindings = { { .buffer = s.constants }, { .buffer = s.sections } },   // b8, t21
					.debugName = "Set_Trail" });
			}
			s.capacity = capacity;
			if (!s.set.IsValid())
			{
				static bool warned = false;
				if (!warned)
				{
					Log::Error("검 궤적 GPU 리소스를 만들지 못함 (maxSections %u). 이 궤적은 건너뜀.", capacity);
				}
				warned = true;
				s.capacity = 0;   // 다음 프레임에 다시 시도
				continue;
			}
		}

		s.sectionCount = static_cast<uint32_t>(out.size());
		m_device->UpdateBuffer(s.sections, out.data(), s.sectionCount * static_cast<uint32_t>(sizeof(TrailSection)));   // 프레임에 한 번 (Dynamic)

		TrailConstants c = {};
		const float intensity = (std::max)(tr.intensity, 0.0f);
		c.color = XMFLOAT3((std::max)(tr.color.x, 0.0f) * intensity, (std::max)(tr.color.y, 0.0f) * intensity, (std::max)(tr.color.z, 0.0f) * intensity);
		c.lifetime = lifetime;
		c.drift = tr.drift;
		c.opacity = std::clamp(tr.opacity, 0.0f, 1.0f);
		c.headGlow = (std::max)(tr.headGlow, 0.0f);
		c.streaks = (std::max)(tr.streaks, 0.5f);
		c.erosion = std::clamp(tr.erosion, 0.0f, 1.0f);
		c.softDistance = (std::max)(tr.softness, 0.0f);
		c.time = static_cast<float>(std::fmod(now, kTrailTimeWrap));
		c.blendMode = tr.blendMode == 0 ? 0u : 1u;
		c.sectionCount = s.sectionCount;
		m_device->UpdateBuffer(s.constants, &c, sizeof(c));

		m_activeTrailKeys.push_back(frame.key);
		++m_stats.trails;
		m_stats.trailSections += s.sectionCount;
	}

	// 이번 프레임에 모이지 않은 궤적 (오브젝트·컴포넌트 삭제, 꺼짐, --trails=0) 은 기록과 GPU 리소스를 지움.
	for (auto it = m_trails.begin(); it != m_trails.end();)
	{
		if (it->second.lastSeenFrame == m_frameNumber)
		{
			++it;
			continue;
		}
		TrailState& s = it->second;
		m_device->DestroyResourceSet(s.set);
		m_device->DestroyBuffer(s.sections);
		m_device->DestroyBuffer(s.constants);
		it = m_trails.erase(it);
	}
}

void Renderer::DrawTrails(RHI::CommandList& cmd, const ViewTarget& view)
{
	if (!view.particleDepthSet.IsValid()) return;
	const PipelineHandle pipeline = GetTrailPipeline();
	if (!pipeline.IsValid()) return;
	cmd.SetPipelineState(pipeline);
	++m_stats.pipelineSwitches;
	// 셋: 0 = 프레임 (b0 = 이 뷰의 카메라), 1 = 궤적 (b8, t21), 2 = 이 뷰의 깊이 (t23, 소프트 페이드).
	// 셋 번호가 파티클·비 패스와 같음.
	cmd.SetResourceSet(kSetFrame, m_frameSet);
	cmd.SetResourceSet(kSetParticleDepth, view.particleDepthSet);
	m_stats.resourceSetSwitches += 2;
	for (const uint64_t key : m_activeTrailKeys)
	{
		const TrailState& s = m_trails[key];
		if (s.sectionCount < 2 || !s.set.IsValid()) continue;   // 업로드 뒤 기록을 비웠으면 (ClearTrailHistory) 그리지 않음
		cmd.SetResourceSet(kSetParticle, s.set);
		cmd.Draw((s.sectionCount - 1) * 6u, 0);   // 구간 하나 = 사각형 = 정점 6 개. 정점 버퍼 없음
		++m_stats.draws;
		++m_stats.resourceSetSwitches;
	}
}

PipelineHandle Renderer::GetTrailPipeline()
{
	if (m_trailPipeline.IsValid()) return m_trailPipeline;
	m_trailPipeline = m_device->CreatePipeline(m_passDesc[Pass_Trail]);   // 타깃 포맷까지 BuildPassDescs 가 채움
	return m_trailPipeline;
}

void Renderer::ClearTrailHistory()
{
	for (auto& [key, s] : m_trails)
	{
		s.samples.clear();
		s.wasEmitting = false;
		s.sectionCount = 0;
	}
}

void Renderer::DestroyTrails()
{
	if (m_device != nullptr)
	{
		for (auto& [key, s] : m_trails)
		{
			m_device->DestroyResourceSet(s.set);
			m_device->DestroyBuffer(s.sections);
			m_device->DestroyBuffer(s.constants);
		}
	}
	m_trails.clear();
	m_activeTrailKeys.clear();
	m_frameTrails.clear();
	m_trailScratch.clear();
}
