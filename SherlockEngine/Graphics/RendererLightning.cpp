#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "Graphics/ShaderConstants.h"
#include "Scene/GameObject.h"
#include "Scene/Lightning.h"
#include "Scene/Camera.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>

// 낙뢰 (Renderer 의 멤버 함수를 파일만 나눠 구현함). 설계: docs/features/lightning/lightning-plan.html.
//
// 프레임 안에서 번개가 지나는 길:
//   ComputeEffectDt (Render 맨 앞)    효과 dt (파티클·궤적과 같은 값)
//   AdvanceLightning                  번개 시계 += dt. 번개마다 낙뢰 시작 판단 (자동 간격 또는 strikeSerial 변화)
//                                     → 새 낙뢰면 뇌격 시각·세기와 모양(중점 변위 + 가지)을 정함.
//                                     이번 프레임 밝기 곡선 → 임시 점광원 목록과 전역 번쩍임 값
//                                     (BuildGpuLights·UploadPerFrameConstants·UploadLights 가 씀).
//                                     지난 프레임에 복사한 값으로 돎 — 컴포넌트 포인터는 쓰지 않음
//   BuildDrawList → CollectLightning  컴포넌트와 낙하 지점(오브젝트 월드 위치)을 m_frameLightning 에 담음.
//                                     상태를 바꾸지 않음 — 그리기 목록 캐시 검증이 한 프레임에 두 번 불러도 같은 결과
//   UpdateLightning (업로드 구간)     목록에 상태를 맞춤 (새 키 = 첫 낙뢰 대기 시작, 빠진 키 = 지움),
//                                     값 복사, 그리는 번개의 점·b8 올림
//   ApplyHdrEffects → DrawLightning   TAA·모션 블러·가우시안 블러 뒤, 블룸 앞.
//                                     hdr 에 가산, 깊이는 PS 가 t23 으로 직접 비교
//
// 모양: 하늘의 시작점 S 와 낙하 지점 E 사이를 중점 변위로 꺾고,
// 본줄기 앞쪽 세 단계의 가운데 점에서 확률로 가지를 침 (한 차례만).
// 점 배열은 본줄기 뒤에 가지들을 이어 붙이고,
// 각 줄의 첫 점은 밝기에 음수 부호로 표시 (셰이더가 줄 사이를 잇지 않음).
// 같은 낙뢰의 재뇌격은 같은 모양.
// 난수는 hash(seed, 낙뢰 번호) — 같은 씬·같은 고정 dt 면 실행마다 같은 번개.

using namespace DirectX;

namespace
{
	constexpr uint64_t kLightningPerObject = 16;   // 키 = 오브젝트 ID × 16 + 순번 (이미터·궤적과 같은 규칙)
	constexpr uint32_t kMaxStrokes = 8;            // LightningState::strokeTimes 크기
	constexpr int kMaxGenerations = 10;            // 본줄기 선분 1024 개
	constexpr uint32_t kMaxLightsPerBolt = 4;
	constexpr float kFlashCap = 1.5f;              // 전역 번쩍임 값 f 의 상한 (여러 번개가 겹칠 때)
	constexpr float kLightLift = 1.5f;             // 점광원을 본줄기 점보다 이만큼 위로 (바닥에 붙은 광원은 감쇠가 튐)

	// PCG (Jarzynski & Olano 2020). Trail.hlsli·Particle.hlsli 의 해시와 같은 식.
	uint32_t Pcg(uint32_t v)
	{
		const uint32_t state = v * 747796405u + 2891336453u;
		const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
		return (word >> 22u) ^ word;
	}

	uint32_t Hash3(uint32_t a, uint32_t b, uint32_t c)
	{
		return Pcg(a ^ Pcg(b ^ Pcg(c)));
	}

	// 상태 없는 난수열 (씨앗만으로 정해짐 — 결정적)
	struct Rng
	{
		uint32_t state;
		float Next()   // [0, 1)
		{
			state = Pcg(state);
			return static_cast<float>(state >> 8) * (1.0f / 16777216.0f);
		}
		float Range(float lo, float hi) { return lo + (hi - lo) * Next(); }
	};

	// dir 에 수직인 무작위 단위 벡터
	XMVECTOR RandomPerpendicular(FXMVECTOR dir, Rng& rng)
	{
		const float z = rng.Range(-1.0f, 1.0f);
		const float phi = rng.Range(0.0f, XM_2PI);
		const float r = std::sqrt((std::max)(1.0f - z * z, 0.0f));
		XMVECTOR v = XMVectorSet(r * std::cos(phi), r * std::sin(phi), z, 0.0f);
		v = v - dir * XMVector3Dot(v, dir);
		if (XMVectorGetX(XMVector3LengthSq(v)) < 1e-8f)
		{
			v = XMVector3Cross(dir, XMVectorSet(1.0f, 0.0f, 0.0f, 0.0f));
		}
		return XMVector3Normalize(v);
	}

	// 중점 변위: from → to 를 generations 번 반으로 나누며 가운데 점을 수직으로 밂
	// (미는 양 = 선분 길이 × jaggedness × [−1, 1]).
	void Displace(std::vector<XMVECTOR>& line, FXMVECTOR from, FXMVECTOR to, int generations, float jaggedness, Rng& rng)
	{
		line.clear();
		line.push_back(from);
		line.push_back(to);
		std::vector<XMVECTOR> next;
		for (int g = 0; g < generations; ++g)
		{
			next.clear();
			next.reserve(line.size() * 2);
			for (size_t i = 0; i + 1 < line.size(); ++i)
			{
				const XMVECTOR a = line[i];
				const XMVECTOR b = line[i + 1];
				const XMVECTOR d = b - a;
				const float length = XMVectorGetX(XMVector3Length(d));
				XMVECTOR mid = (a + b) * 0.5f;
				if (length > 1e-5f)
				{
					mid += RandomPerpendicular(d / length, rng) * (length * jaggedness * rng.Range(-1.0f, 1.0f));
				}
				next.push_back(a);
				next.push_back(mid);
			}
			next.push_back(line.back());
			line.swap(next);
		}
	}

	float Smooth01(float x)
	{
		x = std::clamp(x, 0.0f, 1.0f);
		return x * x * (3.0f - 2.0f * x);
	}
}

void Renderer::CollectLightning(const GameObject& object, const XMMATRIX& world)
{
	if (!m_settings.lightning) return;   // 끄면 모으지 않음 → UpdateLightning 이 상태를 지움 (이 기능 전과 같은 화면)
	uint64_t index = 0;
	for (const auto& behaviour : object.GetBehaviours())
	{
		const Lightning* lightning = dynamic_cast<const Lightning*>(behaviour.get());
		if (lightning == nullptr) continue;
		const uint64_t key = object.GetId() * kLightningPerObject + (std::min)(index++, kLightningPerObject - 1);
		if (!lightning->enabled) continue;

		FrameLightning frame;
		frame.key = key;
		frame.lightning = lightning;
		XMStoreFloat3(&frame.target, world.r[3]);
		m_frameLightning.push_back(frame);
	}
}

void Renderer::AdvanceLightning(const Camera& camera)
{
	m_lightningLights.clear();
	m_lightningFlash = 0.0f;
	m_lightningFlashAmbient = 1.0f;
	m_lightningFlashSky = 0.0f;
	m_lightningTime += m_effectDt;
	if (!m_settings.lightning) return;   // 끄면 시간만 흐름 (상태는 UpdateLightning 이 지움)
	const double now = m_lightningTime;

	const XMFLOAT3 eye = camera.GetPosition();
	float flashSum = 0.0f, ambientSum = 0.0f, skySum = 0.0f;

	for (auto& [key, s] : m_lightning)
	{
		if (!s.initialized) continue;   // 처음 보인 프레임의 UpdateLightning 이 첫 낙뢰 대기를 정함
		const LightningParams& p = s.params;

		// ---- 낙뢰 시작 ----
		const bool serialChanged = p.strikeSerial != s.lastSerial;
		s.lastSerial = p.strikeSerial;
		if ((p.autoStrike && now >= s.nextStrike) || serialChanged)
		{
			const uint32_t seed = static_cast<uint32_t>(p.seed);
			Rng timing{ Hash3(seed, s.strikeIndex, 1u) };
			const float leader = (std::max)(p.leaderTime, 0.0f);
			const float hold = (std::max)(p.strokeHold, 0.0f);
			const float decay = (std::max)(p.strokeDecay, 0.001f);
			const uint32_t maxStrokes = static_cast<uint32_t>(std::clamp(p.strokes, 1, static_cast<int>(kMaxStrokes)));
			s.strokeCount = (std::min)(1u + static_cast<uint32_t>(timing.Next() * static_cast<float>(maxStrokes)), maxStrokes);
			s.strokeTimes[0] = leader;
			s.strokePeaks[0] = 1.0f;
			for (uint32_t k = 1; k < s.strokeCount; ++k)
			{
				s.strokeTimes[k] = s.strokeTimes[k - 1] + hold + (std::max)(p.strokeGap, 0.0f) * timing.Range(0.6f, 1.4f);
				s.strokePeaks[k] = timing.Range(0.6f, 0.9f);
			}
			// 끝: 마지막 뇌격의 줄어듦이 거의 0 이 될 때(5 시간 상수)와 잔광이 끝날 때 중 늦은 쪽
			const float lastEnd = s.strokeTimes[s.strokeCount - 1] + hold;
			s.duration = lastEnd + (std::max)(decay * 5.0f, (std::max)(p.afterglow, 0.0f));

			// 모양: 시작점 S = 낙하 지점 위 height, 옆으로 startSpread 원 안
			Rng shape{ Hash3(seed, s.strikeIndex, 2u) };
			// 낙하 지점: 오브젝트 위치 + targetSpread 원 안의 수평 오프셋.
			// 난수는 용도 4 로 따로 (0 이면 모양·간격 난수가 예전과 같음)
			XMVECTOR end = XMLoadFloat3(&s.target);
			if (p.targetSpread > 0.0f)
			{
				Rng spread{ Hash3(seed, s.strikeIndex, 4u) };
				const float spreadAngle = spread.Range(0.0f, XM_2PI);
				const float spreadRadius = p.targetSpread * std::sqrt(spread.Next());   // 원 안에 고르게
				end += XMVectorSet(spreadRadius * std::cos(spreadAngle), 0.0f, spreadRadius * std::sin(spreadAngle), 0.0f);
			}
			XMStoreFloat3(&s.strikeTarget, end);
			const float angle = shape.Range(0.0f, XM_2PI);
			const float radius = (std::max)(p.startSpread, 0.0f) * std::sqrt(shape.Next());
			const XMVECTOR start = end + XMVectorSet(radius * std::cos(angle), (std::max)(p.height, 1.0f), radius * std::sin(angle), 0.0f);
			const int generations = std::clamp(p.generations, 1, kMaxGenerations);
			const float jaggedness = (std::max)(p.jaggedness, 0.0f);

			std::vector<XMVECTOR> mainLine;
			Displace(mainLine, start, end, generations, jaggedness, shape);
			std::vector<float> cumulative(mainLine.size(), 0.0f);
			for (size_t i = 1; i < mainLine.size(); ++i)
			{
				cumulative[i] = cumulative[i - 1] + XMVectorGetX(XMVector3Length(mainLine[i] - mainLine[i - 1]));
			}
			const float total = (std::max)(cumulative.back(), 1e-3f);

			s.points.clear();
			for (size_t i = 0; i < mainLine.size(); ++i)
			{
				LightningPoint point = {};
				XMStoreFloat3(&point.position, mainLine[i]);
				point.brightness = i == 0 ? -2.0f : 1.0f;   // 줄의 첫 점: −(1 + 1)
				point.progress = cumulative[i] / total;
				point.isBranch = 0.0f;
				s.points.push_back(point);
			}
			s.mainCount = static_cast<uint32_t>(mainLine.size());

			// 가지: 본줄기 앞쪽 세 단계(또는 단계 수가 적으면 그만큼)의 가운데 점. 선분 N 개면 N >> levels 간격의 점들
			const uint32_t segments = static_cast<uint32_t>(mainLine.size() - 1);
			const int levels = (std::min)(3, generations);
			const uint32_t step = segments >> levels;
			std::vector<XMVECTOR> branchLine;
			for (uint32_t i = step; step > 0 && i < segments; i += step)
			{
				if (shape.Next() >= p.branchChance) continue;
				const XMVECTOR origin = mainLine[i];
				const float distance = XMVectorGetX(XMVector3Length(end - origin));
				const float length = (std::max)(p.branchLength, 0.0f) * distance;
				if (length < 0.5f) continue;
				const float phi = shape.Range(0.0f, XM_2PI);
				const XMVECTOR dir = XMVector3Normalize(XMVectorSet(std::cos(phi), -shape.Range(0.5f, 1.3f), std::sin(phi), 0.0f));
				Displace(branchLine, origin, origin + dir * length, (std::max)(generations - 2, 2), jaggedness, shape);
				float along = 0.0f;
				float branchTotal = 0.0f;
				for (size_t k = 1; k < branchLine.size(); ++k)
				{
					branchTotal += XMVectorGetX(XMVector3Length(branchLine[k] - branchLine[k - 1]));
				}
				branchTotal = (std::max)(branchTotal, 1e-3f);
				for (size_t k = 0; k < branchLine.size(); ++k)
				{
					if (k > 0)
					{
						along += XMVectorGetX(XMVector3Length(branchLine[k] - branchLine[k - 1]));
					}
					const float b = (std::max)(p.branchBrightness, 0.0f) * (1.0f - along / branchTotal);
					LightningPoint point = {};
					XMStoreFloat3(&point.position, branchLine[k]);
					point.brightness = k == 0 ? -(b + 1.0f) : b;
					point.progress = cumulative[i] / total + along / total;
					point.isBranch = 1.0f;
					s.points.push_back(point);
				}
			}

			s.active = true;
			s.strikeStart = now;
			// 다음 자동 낙뢰: 이번 낙뢰 시작부터 [intervalMin, intervalMax] 초 뒤
			Rng interval{ Hash3(seed, s.strikeIndex, 3u) };
			const float lo = (std::max)(p.intervalMin, 0.05f);
			const float hi = (std::max)(p.intervalMax, lo);
			s.nextStrike = now + interval.Range(lo, hi);
			++s.strikeIndex;
		}

		// ---- 밝기 곡선 (docs/features/lightning/lightning-plan.html 3.3) ----
		s.curve = 0.0f;
		s.reveal = 0.0f;
		s.branchFade = 1.0f;
		if (!s.active) continue;
		const float t = static_cast<float>(now - s.strikeStart);
		if (t >= s.duration)
		{
			s.active = false;
			continue;
		}
		const float leader = (std::max)(p.leaderTime, 0.0f);
		const float hold = (std::max)(p.strokeHold, 0.0f);
		const float decay = (std::max)(p.strokeDecay, 0.001f);
		if (t < leader)
		{
			// 선도: 위에서부터 희미하게 내려옴
			s.reveal = t / leader;
			s.curve = (std::max)(p.leaderBrightness, 0.0f);
		}
		else
		{
			s.reveal = 2.0f;   // 뇌격부터는 전부 (진행도는 1 을 조금 넘을 수 있음 — 가지 끝)
			for (uint32_t k = 0; k < s.strokeCount; ++k)
			{
				const float since = t - s.strokeTimes[k];
				if (since < 0.0f) break;
				const float v = s.strokePeaks[k] * (since <= hold ? 1.0f : std::exp(-(since - hold) / decay));
				s.curve = (std::max)(s.curve, v);
			}
			// 잔광: 마지막 뇌격 뒤 afterglow 동안 마지막 정점의 afterglowLevel 배에서 0 으로
			const uint32_t last = s.strokeCount - 1;
			const float glowStart = s.strokeTimes[last] + hold;
			if (t >= glowStart && p.afterglow > 0.0f)
			{
				const float glow = std::clamp(p.afterglowLevel, 0.0f, 1.0f) * s.strokePeaks[last] * (1.0f - Smooth01((t - glowStart) / p.afterglow));
				s.curve = (std::max)(s.curve, glow);
			}
			// 가지는 첫 뇌격 뒤 빨리 어두워짐 (재뇌격은 본줄기만 다시 밝힘)
			const float firstEnd = s.strokeTimes[0] + hold;
			s.branchFade = t <= firstEnd ? 1.0f : std::exp(-(t - firstEnd) / decay);
		}
		if (s.curve <= 1e-4f || s.mainCount < 2) continue;

		// ---- 조명 번쩍임 (2단계) ----
		if (!m_settings.lightningFlash) continue;
		const bool striking = t >= leader;   // 선도는 희미해서 조명을 움직이지 않음
		if (!striking) continue;
		const float dx = s.strikeTarget.x - eye.x, dy = s.strikeTarget.y - eye.y, dz = s.strikeTarget.z - eye.z;   // 이번 낙뢰의 낙하 지점까지
		const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
		const float falloff = p.flashRange > 0.0f ? 1.0f - Smooth01(distance / p.flashRange) : 0.0f;
		const float f = s.curve * falloff;
		flashSum += f;
		ambientSum += (std::max)(p.flashAmbient, 0.0f) * f;
		skySum += (std::max)(p.flashSky, 0.0f) * f;

		const uint32_t lightCount = static_cast<uint32_t>(std::clamp(p.lightCount, 0, static_cast<int>(kMaxLightsPerBolt)));
		const Light defaults;
		for (uint32_t i = 0; i < lightCount; ++i)
		{
			// 본줄기 아래쪽: 낙하 지점에서 경로의 2 % ~ 17 % 위 (1 개면 2 %)
			const float fraction = lightCount > 1 ? 0.02f + 0.15f * static_cast<float>(i) / static_cast<float>(lightCount - 1) : 0.02f;
			const uint32_t index = (s.mainCount - 1) - static_cast<uint32_t>(std::lround(fraction * static_cast<float>(s.mainCount - 1)));
			GpuLight light = {};
			light.position = s.points[index].position;
			light.position.y += kLightLift;
			light.intensity = (std::max)(p.lightIntensity, 0.0f) * s.curve / static_cast<float>(lightCount);
			light.direction = XMFLOAT3(0.0f, -1.0f, 0.0f);
			light.range = (std::max)(p.lightRange, 0.1f);
			light.color = p.color;
			light.type = static_cast<uint32_t>(LightType::Point);
			light.attenuation = defaults.attenuation;
			light.innerConeCos = defaults.innerConeCos;
			light.outerConeCos = defaults.outerConeCos;
			light.castShadows = 0;
			light.shadowIndex = -1;
			m_lightningLights.push_back(light);
		}
	}

	// 전역 번쩍임: 여러 번개가 겹치면 합을 kFlashCap 으로 자름 (배율들도 같은 비율로)
	if (flashSum > 0.0f)
	{
		const float scale = flashSum > kFlashCap ? kFlashCap / flashSum : 1.0f;
		m_lightningFlash = flashSum * scale;
		m_lightningFlashAmbient = 1.0f + ambientSum * scale;
		m_lightningFlashSky = skySum * scale;
	}
	m_stats.lightningFlash = m_lightningFlash;
	m_stats.lightningLights = static_cast<uint32_t>(m_lightningLights.size());
}

void Renderer::UpdateLightning()
{
	m_activeLightningKeys.clear();
	for (const FrameLightning& frame : m_frameLightning)
	{
		LightningState& s = m_lightning[frame.key];
		if (s.lastSeenFrame == m_frameNumber) continue;   // 같은 키가 두 번 (오브젝트 ID 중복) — 첫 것만
		s.lastSeenFrame = m_frameNumber;
		s.params = static_cast<const LightningParams&>(*frame.lightning);   // 다음 프레임 앞 AdvanceLightning 이 씀
		s.target = frame.target;
		if (!s.initialized)
		{
			// 처음 보였거나 기록을 비운 뒤: firstDelay 뒤 첫 낙뢰.
			// 스크립트 번호는 지금 값을 기준으로 (이미 올라가 있어도 치지 않음)
			s.initialized = true;
			s.active = false;
			s.strikeIndex = 0;
			s.lastSerial = s.params.strikeSerial;
			s.nextStrike = m_lightningTime + (std::max)(s.params.firstDelay, 0.0f);
		}
		if (!s.active || s.curve <= 1e-4f || s.points.size() < 2) continue;

		// ---- GPU 버퍼·셋 (처음이거나 모자라면 새로 만듦. 옛 것은 D3D12 에서 지연 해제) ----
		const uint32_t count = static_cast<uint32_t>(s.points.size());
		if (s.capacity < count || !s.set.IsValid())
		{
			m_device->DestroyResourceSet(s.set);
			m_device->DestroyBuffer(s.pointBuffer);
			s.set = {};
			s.pointBuffer = {};
			uint32_t capacity = 256;
			while (capacity < count)
			{
				capacity *= 2;
			}
			if (!s.constants.IsValid())
			{
				s.constants = m_device->CreateBuffer(BufferDesc{ .size = sizeof(LightningConstants), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_Constant, .debugName = "CB_Lightning" });
			}
			s.pointBuffer = m_device->CreateBuffer(BufferDesc{ .size = capacity * static_cast<uint32_t>(sizeof(LightningPoint)), .usage = BufferUsage::Dynamic, .bindFlags = BufferBind_ShaderResource, .stride = sizeof(LightningPoint), .debugName = "SB_LightningPoints" });
			if (s.constants.IsValid() && s.pointBuffer.IsValid())
			{
				s.set = m_device->CreateResourceSet(ResourceSetDesc{
					.layout = m_layouts[Layout_Trail],   // b8 + t21 — 궤적과 같은 모양
					.bindings = { { .buffer = s.constants }, { .buffer = s.pointBuffer } },
					.debugName = "Set_Lightning" });
			}
			s.capacity = capacity;
			if (!s.set.IsValid())
			{
				static bool warned = false;
				if (!warned)
				{
					Log::Error("낙뢰 GPU 리소스를 만들지 못함 (점 %u 개). 이 번개는 건너뜀.", count);
				}
				warned = true;
				s.capacity = 0;   // 다음 프레임에 다시 시도
				continue;
			}
		}

		// Dynamic 버퍼는 그리는 프레임마다 올림 (D3D12 는 프레임마다 다른 영역)
		m_device->UpdateBuffer(s.pointBuffer, s.points.data(), count * static_cast<uint32_t>(sizeof(LightningPoint)));
		s.uploadedCount = count;

		const LightningParams& p = s.params;
		LightningConstants c = {};
		const float intensity = (std::max)(p.intensity, 0.0f);
		c.color = XMFLOAT3((std::max)(p.color.x, 0.0f) * intensity, (std::max)(p.color.y, 0.0f) * intensity, (std::max)(p.color.z, 0.0f) * intensity);
		c.curve = s.curve;
		c.reveal = s.reveal;
		c.width = (std::max)(p.width, 0.001f);
		c.coreWidth = std::clamp(p.coreWidth, 0.0f, 1.0f);
		c.minPixelWidth = (std::max)(p.minPixelWidth, 0.0f);
		c.softDistance = (std::max)(p.softness, 0.0f);
		c.branchFade = s.branchFade;
		c.pointCount = count;
		m_device->UpdateBuffer(s.constants, &c, sizeof(c));

		m_activeLightningKeys.push_back(frame.key);
		++m_stats.lightning;
		m_stats.lightningPoints += count;
	}

	// 이번 프레임에 모이지 않은 번개 (오브젝트·컴포넌트 삭제, 꺼짐, --lightning=0) 는 상태와 GPU 리소스를 지움.
	for (auto it = m_lightning.begin(); it != m_lightning.end();)
	{
		if (it->second.lastSeenFrame == m_frameNumber)
		{
			++it;
			continue;
		}
		LightningState& s = it->second;
		m_device->DestroyResourceSet(s.set);
		m_device->DestroyBuffer(s.pointBuffer);
		m_device->DestroyBuffer(s.constants);
		it = m_lightning.erase(it);
	}
}

void Renderer::DrawLightning(RHI::CommandList& cmd, const ViewTarget& view)
{
	if (!view.particleDepthSet.IsValid() || !view.hdr.IsValid()) return;
	const PipelineHandle pipeline = GetLightningPipeline();
	if (!pipeline.IsValid()) return;

	// hdr 에 덧그림 (Load). 깊이는 붙이지 않음 — 이미 DepthRead 상태로 t23 에서 읽음 (ApplyHdrEffects 앞의 배리어)
	cmd.Barrier(view.hdr, ResourceState::RenderTarget);
	const RenderPassDesc pass{
		.colors = { { .texture = view.hdr, .load = LoadOp::Load } },
		.colorCount = 1,
		.debugName = "Lightning",
	};
	cmd.BeginRenderPass(pass);
	cmd.SetPipelineState(pipeline);
	++m_stats.pipelineSwitches;
	// 셋: 0 = 프레임 (b0 = 이 뷰의 카메라), 1 = 번개 (b8, t21), 2 = 이 뷰의 깊이 (t23). 셋 번호가 궤적 패스와 같음.
	cmd.SetResourceSet(kSetFrame, m_frameSet);
	cmd.SetResourceSet(kSetParticleDepth, view.particleDepthSet);
	m_stats.resourceSetSwitches += 2;
	for (const uint64_t key : m_activeLightningKeys)
	{
		const LightningState& s = m_lightning[key];
		if (s.uploadedCount < 2 || !s.set.IsValid()) continue;
		cmd.SetResourceSet(kSetParticle, s.set);
		cmd.Draw((s.uploadedCount - 1) * 6u, 0);   // 구간 하나 = 사각형 = 정점 6 개. 정점 버퍼 없음
		++m_stats.draws;
		++m_stats.resourceSetSwitches;
	}
	cmd.EndRenderPass();
	cmd.Barrier(view.hdr, ResourceState::ShaderResource);   // 블룸·톤 패스가 읽음
}

PipelineHandle Renderer::GetLightningPipeline()
{
	if (m_lightningPipeline.IsValid()) return m_lightningPipeline;
	m_lightningPipeline = m_device->CreatePipeline(m_passDesc[Pass_Lightning]);   // 타깃 포맷까지 BuildPassDescs 가 채움
	return m_lightningPipeline;
}

void Renderer::ClearLightningHistory()
{
	// 진행 중 낙뢰를 끊고 다음 UpdateLightning 이 첫 낙뢰 대기(firstDelay)부터 다시 정하게 함 —
	// 재생할 때마다 같은 시각·같은 모양
	for (auto& [key, s] : m_lightning)
	{
		s.initialized = false;
		s.active = false;
		s.curve = 0.0f;
		s.strikeIndex = 0;
	}
	m_lightningLights.clear();
	m_lightningFlash = 0.0f;
	m_lightningFlashAmbient = 1.0f;
	m_lightningFlashSky = 0.0f;
	m_activeLightningKeys.clear();
}

void Renderer::DestroyLightning()
{
	if (m_device != nullptr)
	{
		for (auto& [key, s] : m_lightning)
		{
			m_device->DestroyResourceSet(s.set);
			m_device->DestroyBuffer(s.pointBuffer);
			m_device->DestroyBuffer(s.constants);
		}
	}
	m_lightning.clear();
	m_activeLightningKeys.clear();
	m_frameLightning.clear();
	m_lightningLights.clear();
}
