#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Graphics/Mesh.h"
#include "Graphics/Model.h"
#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include "Scene/Scene.h"
#include "Scene/Camera.h"
#include "Scene/GameObject.h"
#include "Scene/Rain.h"
#include "Scene/SkinPose.h"
#include "Scene/WaterInteractor.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

// 웅덩이 파동 (Renderer 의 멤버 함수를 파일만 나눠 구현함). 설계: docs/features/puddle-water/puddle-water-plan.html (3.4~3.6·4.2~4.6).
//
// 카메라 xz 중심 Rain::waveSize 사각형을 waveResolution² 칸 높이장으로 덮고 1/60 초 고정 걸음으로 파동 방정식을 풂. 프레임 안에서:
//   Prepare            PrepareRainWaves: 걸음 수 (시간 누산, 최대 4), 격자 중심 (칸 단위 스냅, 걸음을 하는 프레임에만 옮김), 발 목록
//                      (WaterInteractor 의 발 조인트·시험용 발) → m_frameWave (b4 값), b0 rainWave
//   렌더 패스 밖       DispatchRainWaves: RainWaveSim × 걸음 수 (높이 세 장을 돌려 씀) → RainWaveSlope (기울기·높이 → 프레임 셋 t43)
//   G-buffer / 포워드  재질 PS 의 ApplyWetNormal (MaterialSurface.hlsli) 이 웅덩이 노멀에 파동 기울기를 더함
// 흔드는 것 (WaterInteractor·시험용 발) 이 없으면 텍스처도 만들지 않고 아무것도 하지 않음 (b0 rainWave = 0).

using namespace DirectX;

namespace
{
	constexpr float kWaveStep = 1.0f / 60.0f;      // 고정 걸음 Δt (초)
	constexpr uint32_t kMaxWaveSteps = 4;          // 프레임마다 최대 걸음 수 (넘는 시간은 버림 — 15 fps 아래에서는 파동이 느려짐)
	constexpr float kStableCourant = 0.70710678f;  // c·Δt/Δx 의 안정 상한 1/√2
	constexpr float kSpeedMargin = 0.9f;           // 속력 상한 = 안정 상한의 90 %
	constexpr float kPressDepth = 0.002f;          // 발이 걸음마다 깎는 최대 깊이 (m, strength 1)
	constexpr float kFullSpeed = 1.5f;             // 이 속력 (m/s) 에서 깎는 깊이가 최대
	constexpr float kStompDepth = 0.002f;          // 발이 막 닿은 걸음에 더 깎는 깊이 (m, strength 1) — 디딤 물결
	constexpr float kIdleHalfLives = 10.0f;        // 마지막 발이 사라진 뒤 반감기 10 번 (진폭 1/1024) 이 지나면 멈추고 지움
	constexpr float kTestCircleRadius = 1.5f;      // 시험용 발 circle: 반지름 (m)
	constexpr float kTestCircleSpeed = 1.2f;       // 시험용 발 circle: 속력 (m/s)
	constexpr float kTestRadius = 0.12f;           // 시험용 발의 가우스 반지름 (m) — WaterInteractor 기본값과 같음
	constexpr float kTestPulseDepth = 0.002f;      // 시험용 발 pulse: 첫 걸음에 한 번 깎는 깊이 (m). 디버그 뷰 25 (× 100) 가 포화되지 않는 크기

	// 256·512·1024 중 가장 가까운 것.
	uint32_t SnapWaveResolution(int value)
	{
		if (value <= 384) return 256;
		if (value <= 768) return 512;
		return 1024;
	}

	std::string ToLower(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return text;
	}

	// "toe, foot" → { "toe", "foot" } (소문자, 앞뒤 공백 뺌, 빈 칸 버림)
	std::vector<std::string> SplitNames(const std::string& names)
	{
		std::vector<std::string> result;
		size_t start = 0;
		while (start <= names.size())
		{
			size_t end = names.find(',', start);
			if (end == std::string::npos) end = names.size();
			std::string token = names.substr(start, end - start);
			const size_t first = token.find_first_not_of(" \t");
			const size_t last = token.find_last_not_of(" \t");
			if (first != std::string::npos)
			{
				result.push_back(ToLower(token.substr(first, last - first + 1)));
			}
			start = end + 1;
		}
		return result;
	}

	// 이 오브젝트나 자손 중 스켈레톤 포즈가 있는 첫 스킨 메시 오브젝트 (모델은 루트 아래 자식 메시로 들어옴).
	const GameObject* FindSkinnedDescendant(const GameObject& object)
	{
		const Mesh* mesh = object.GetMesh();
		if (mesh != nullptr && mesh->IsSkinned() && !object.GetSkeletonPose().jointToObject.empty()) return &object;
		for (const GameObject* child : object.GetChildren())
		{
			if (const GameObject* found = FindSkinnedDescendant(*child)) return found;
		}
		return nullptr;
	}

	struct WaveFoot
	{
		float x = 0.0f;
		float z = 0.0f;
		float radius = 0.0f;
		float depth = 0.0f;   // 걸음마다
		float stomp = 0.0f;   // 첫 걸음에만 더함
		float distance2 = 0.0f;   // 카메라까지 (xz)
	};
}

void Renderer::ClearRainWaveHeights()
{
	m_waveHasState = false;
	m_waveAccum = 0.0;
	m_waveStepCount = 0;
	m_waveIdleTime = 0.0f;
	m_waveFootHistory.clear();
	m_wavePendingShiftX = m_wavePendingShiftZ = 0;
}

bool Renderer::EnsureRainWaveTargets(uint32_t resolution)
{
	if (m_waveResolution == resolution && m_waveSlope.IsValid()) return true;
	if (m_waveFailed) return false;
	DestroyRainWaveTargets();
	bool ok = true;
	for (uint32_t i = 0; i < 3 && ok; ++i)
	{
		const std::string name = "RainWaveHeight" + std::to_string(i);
		m_waveHeights[i] = m_device->CreateTexture(TextureDesc{
			.width = resolution,
			.height = resolution,
			.format = Format::R32_FLOAT,
			.mipLevels = 1,
			.bindFlags = TextureBind_ShaderResource | TextureBind_UnorderedAccess,
			.debugName = name.c_str(),
		});
		ok = m_waveHeights[i].IsValid();
	}
	if (ok)
	{
		m_waveSlope = m_device->CreateTexture(TextureDesc{
			.width = resolution,
			.height = resolution,
			.format = Format::R16G16B16A16_FLOAT,
			.mipLevels = 1,
			.bindFlags = TextureBind_ShaderResource | TextureBind_UnorderedAccess,
			.debugName = "RainWaveSlope",
		});
		ok = m_waveSlope.IsValid();
	}
	for (uint32_t i = 0; i < 3 && ok; ++i)
	{
		// 순서 = CreateLayouts 의 Layout_RainWaveSim: b0, b4, t45 h[n] = h[i], t46 h[n−1] = h[(i+2)%3], u0 h[n+1] = h[(i+1)%3]
		const std::string simName = "Set_RainWaveSim" + std::to_string(i);
		m_waveSimSets[i] = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_RainWaveSim],
			.bindings = { { .buffer = m_perFrameCB }, { .buffer = m_waveCB }, { .texture = m_waveHeights[i] }, { .texture = m_waveHeights[(i + 2) % 3] },
						  { .texture = m_waveHeights[(i + 1) % 3] } },
			.debugName = simName.c_str(),
		});
		// Layout_RainWaveSlope: b4, t45 최신 높이 = h[i], u0 기울기·높이
		const std::string slopeName = "Set_RainWaveSlope" + std::to_string(i);
		m_waveSlopeSets[i] = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_RainWaveSlope],
			.bindings = { { .buffer = m_waveCB }, { .texture = m_waveHeights[i] }, { .texture = m_waveSlope } },
			.debugName = slopeName.c_str(),
		});
		ok = m_waveSimSets[i].IsValid() && m_waveSlopeSets[i].IsValid();
	}
	if (!ok)
	{
		Log::Error("웅덩이 파동: 높이장 텍스처 생성 실패 (%u²). 파동 없이 그림.", resolution);
		DestroyRainWaveTargets();
		m_waveFailed = true;
		return false;
	}
	m_waveResolution = resolution;
	m_waveCurrent = 0;
	ClearRainWaveHeights();
	Log::Info("웅덩이 파동 높이장 생성 (%u², R32F × 3 + RGBA16F)", resolution);
	return true;
}

void Renderer::DestroyRainWaveTargets()
{
	if (m_device == nullptr) return;
	for (uint32_t i = 0; i < 3; ++i)
	{
		for (ResourceSetHandle* set : { &m_waveSimSets[i], &m_waveSlopeSets[i] })
		{
			if (set->IsValid()) m_device->DestroyResourceSet(*set);
			*set = ResourceSetHandle{};
		}
		if (m_waveHeights[i].IsValid()) m_device->DestroyTexture(m_waveHeights[i]);
		m_waveHeights[i] = TextureHandle{};
	}
	if (m_waveSlope.IsValid()) m_device->DestroyTexture(m_waveSlope);
	m_waveSlope = TextureHandle{};
	m_waveResolution = 0;
	m_waveTexturesReady = false;
	m_frameSetRainWave = TextureHandle{};   // 핸들 값이 다시 쓰여도 프레임 셋을 다시 만들게
}

void Renderer::PrepareRainWaves(const Scene& scene, const Camera& camera)
{
	// 이번 프레임에 장면을 움직인 dt (Engine 의 Time — 애니메이션과 같은 시간. --frame-dt 가 있으면 그 값). Render 의 totalTime 은 실제 시계라
	// --frame-dt 로 애니메이션을 고정한 자동 검증에서는 발 속력이 틀어짐.
	const float dt = std::clamp(m_settings.frameDeltaOverride > 0.0f ? m_settings.frameDeltaOverride : m_frameDeltaTime, 0.0f, 0.25f);
	++m_waveFrame;
	FrameWave& frame = m_frameWave;
	frame = FrameWave{};
	m_stats.rainWaves = false;
	m_stats.rainWaveSteps = 0;
	m_stats.rainWaveFeet = 0;
	m_stats.rainWaveStepTotal = 0;
	m_waveFeetDebug.clear();

	// ---- 켜졌는가: 첫 번째 Rain (PrepareRain 이 고른 것) 의 waves + 웅덩이 + 컴퓨트 ----
	const Rain* rain = nullptr;
	if (m_frameRain.active)
	{
		for (const auto& objectPtr : scene.GetObjects())
		{
			if (objectPtr->GetId() != m_frameRain.objectId) continue;
			for (const auto& behaviour : objectPtr->GetBehaviours())
			{
				const Rain* candidate = dynamic_cast<const Rain*>(behaviour.get());
				if (candidate != nullptr && candidate->enabled)
				{
					rain = candidate;
					break;
				}
			}
			break;
		}
	}
	const bool wavesSetting = rain != nullptr && (m_settings.rainWavesOverride >= 0 ? m_settings.rainWavesOverride != 0 : rain->waves);
	const bool puddles = m_frameRain.rainSurface.y > 0.0f;
	if (!wavesSetting || !puddles || !GetComputePipeline(ComputePass_RainWaveSim).IsValid() || !GetComputePipeline(ComputePass_RainWaveSlope).IsValid())
	{
		m_waveHasState = false;   // 다시 켜지면 0 에서 시작
		m_waveRainObject = 0;
		return;
	}
	if (m_waveRainObject != m_frameRain.objectId)
	{
		ClearRainWaveHeights();   // 첫 번째 Rain 이 바뀜
		m_waveRainObject = m_frameRain.objectId;
	}

	// ---- 격자 ----
	const uint32_t resolution = SnapWaveResolution(rain->waveResolution);
	const float size = std::clamp(rain->waveSize, 8.0f, 48.0f);
	const float cell = size / static_cast<float>(resolution);
	const XMFLOAT3 eye = camera.GetPosition();
	const float newMinX = std::round(eye.x / cell) * cell - 0.5f * size;
	const float newMinZ = std::round(eye.z / cell) * cell - 0.5f * size;

	// ---- 발 모으기 (격자 밖은 버림) ----
	std::vector<WaveFoot> feet;
	const auto addFoot = [&](float x, float z, float radius, float depth, float stomp)
	{
		if (depth <= 0.0f && stomp <= 0.0f) return;
		if (x < newMinX - 3.0f * radius || x > newMinX + size + 3.0f * radius || z < newMinZ - 3.0f * radius || z > newMinZ + size + 3.0f * radius) return;
		const float dx = x - eye.x;
		const float dz = z - eye.z;
		feet.push_back(WaveFoot{ x, z, radius, depth, stomp, dx * dx + dz * dz });
	};
	bool sources = false;
	// 시험용 발 (계획 4.5): 걷는 애니메이션에 기대지 않는 자동 검증용
	if (m_settings.rainWaveTest == 1)
	{
		sources = true;
		const float t = static_cast<float>(m_waveStepCount) * kWaveStep;
		const float angle = kTestCircleSpeed / kTestCircleRadius * t;
		const float x = m_settings.rainWaveTestX + kTestCircleRadius * std::cos(angle);
		const float z = m_settings.rainWaveTestZ + kTestCircleRadius * std::sin(angle);
		addFoot(x, z, kTestRadius, kPressDepth * std::clamp(kTestCircleSpeed / kFullSpeed, 0.0f, 1.0f), 0.0f);
		m_waveFeetDebug.push_back(WaveFootDebug{ XMFLOAT3(x, 0.0f, z), kTestRadius, true });
	}
	else if (m_settings.rainWaveTest == 2)
	{
		sources = true;
		if (m_waveStepCount == 0)
		{
			addFoot(m_settings.rainWaveTestX, m_settings.rainWaveTestZ, kTestRadius, 0.0f, kTestPulseDepth);
		}
	}
	// WaterInteractor (계획 3.6, 4단계)
	AssetManager* assets = scene.GetAssets();
	for (const auto& objectPtr : scene.GetObjects())
	{
		const WaterInteractor* interactor = objectPtr->GetBehaviour<WaterInteractor>();
		if (interactor == nullptr || !interactor->enabled) continue;
		sources = true;
		const GameObject& object = *objectPtr;
		const XMFLOAT3 origin = object.GetWorldPosition();
		const float radius = std::clamp(interactor->radius, 0.02f, 1.0f);
		const float strength = std::clamp(interactor->strength, 0.0f, 4.0f);
		const float contactHeight = std::clamp(interactor->contactHeight, 0.0f, 1.0f);

		// 발 위치: 스킨 메시 자손의 조인트 중 이름이 맞는 것. 없으면 오브젝트 위치 하나
		std::vector<XMFLOAT3> positions;
		if (interactor->useFeet && assets != nullptr)
		{
			if (const GameObject* skinned = FindSkinnedDescendant(object))
			{
				const MeshSource* source = scene.GetMeshSource(skinned->GetMesh());
				const Model* model = (source != nullptr && source->type == MeshSource::Type::Model) ? assets->GetModel(source->modelPath) : nullptr;
				int meshNode = -1;
				const ModelSkin* skin = model != nullptr ? FindMeshSkin(*model, source->meshIndex, meshNode) : nullptr;
				const GameObject::SkeletonPose& pose = skinned->GetSkeletonPose();
				if (skin != nullptr && pose.jointToObject.size() == skin->joints.size())
				{
					const std::vector<std::string> names = SplitNames(interactor->footNames);
					const XMMATRIX world = skinned->GetWorldMatrix();
					for (size_t j = 0; j < skin->joints.size(); ++j)
					{
						const uint32_t node = skin->joints[j];
						if (node >= model->nodes.size()) continue;
						const std::string jointName = ToLower(model->nodes[node].name);
						const bool match = std::any_of(names.begin(), names.end(), [&](const std::string& n) { return jointName.find(n) != std::string::npos; });
						if (!match) continue;
						const XMMATRIX jointWorld = XMLoadFloat4x4(&pose.jointToObject[j]) * world;
						XMFLOAT3 p;
						XMStoreFloat3(&p, jointWorld.r[3]);
						positions.push_back(p);
					}
				}
			}
		}
		if (positions.empty())
		{
			positions.push_back(origin);
		}
		for (size_t f = 0; f < positions.size() && f < 64; ++f)
		{
			const XMFLOAT3& p = positions[f];
			const uint64_t key = object.GetId() * 64ull + f;
			WaveFootHistory& history = m_waveFootHistory[key];   // 처음 보는 발이면 frame = 0 (m_waveFrame 은 1 부터)
			const bool contact = p.y - origin.y <= contactHeight;
			const bool known = history.frame != 0 && history.frame + 1 == m_waveFrame;   // 지난 프레임에도 있었음
			float speed = 0.0f;
			if (known && dt > 0.0f)
			{
				const float dx = p.x - history.position.x;
				const float dz = p.z - history.position.z;
				speed = std::sqrt(dx * dx + dz * dz) / dt;
			}
			const bool landed = contact && known && !history.contact;
			history.position = p;
			history.contact = contact;
			history.frame = m_waveFrame;
			m_waveFeetDebug.push_back(WaveFootDebug{ p, radius, contact });
			if (!contact) continue;
			addFoot(p.x, p.z, radius, kPressDepth * strength * std::clamp(speed / kFullSpeed, 0.0f, 1.0f), landed ? kStompDepth * strength : 0.0f);
		}
	}
	// 사라진 발의 기억을 지움 (지난 프레임에 갱신되지 않은 것)
	for (auto it = m_waveFootHistory.begin(); it != m_waveFootHistory.end();)
	{
		it = it->second.frame == m_waveFrame ? std::next(it) : m_waveFootHistory.erase(it);
	}

	// ---- 흔드는 것이 없음: 반감기 10 번까지는 남은 파동을 계속 풀고, 그 뒤 멈추고 지움 ----
	const float halfLife = std::clamp(m_settings.rainWaveHalfLifeOverride > 0.0f ? m_settings.rainWaveHalfLifeOverride : rain->waveHalfLife, 0.1f, 5.0f);
	if (!sources)
	{
		m_waveIdleTime += dt;
		if (!m_waveHasState || m_waveIdleTime > kIdleHalfLives * halfLife)
		{
			m_waveHasState = false;
			return;
		}
	}
	else
	{
		m_waveIdleTime = 0.0f;
	}
	if (!EnsureRainWaveTargets(resolution)) return;

	// ---- 걸음 수 ----
	uint32_t steps = 0;
	if (m_settings.rainWaveFixedStep || m_settings.rainTimeOverride >= 0.0f)
	{
		steps = 1;   // 재현 (계획 4.5): 프레임마다 정확히 한 걸음
	}
	else
	{
		m_waveAccum += dt;
		steps = static_cast<uint32_t>(m_waveAccum / kWaveStep);
		if (steps > kMaxWaveSteps)
		{
			steps = kMaxWaveSteps;
			m_waveAccum = 0.0;   // 밀린 시간은 버림 (느린 프레임이 다음 프레임을 더 느리게 하지 않게)
		}
		else
		{
			m_waveAccum -= steps * static_cast<double>(kWaveStep);
		}
	}

	// ---- 격자 이동 (걸음을 하는 프레임에만): 크기가 바뀌었거나 격자 크기 넘게 옮겨졌으면 지움 ----
	bool clear = !m_waveHasState;
	int32_t shiftX = 0;
	int32_t shiftZ = 0;
	if (steps > 0)
	{
		if (!clear)
		{
			if (std::abs(m_waveGridSize - size) > 1.0e-4f)
			{
				clear = true;
			}
			else
			{
				shiftX = static_cast<int32_t>(std::lround((newMinX - m_waveGridMinX) / cell));
				shiftZ = static_cast<int32_t>(std::lround((newMinZ - m_waveGridMinZ) / cell));
				if (std::abs(shiftX) >= static_cast<int32_t>(resolution) || std::abs(shiftZ) >= static_cast<int32_t>(resolution))
				{
					clear = true;   // 순간 이동
				}
			}
		}
		if (clear)
		{
			shiftX = shiftZ = 0;
			m_waveStepCount = 0;
		}
		m_waveGridMinX = newMinX;
		m_waveGridMinZ = newMinZ;
		m_waveGridSize = size;
	}
	else if (!m_waveHasState)
	{
		return;   // 아직 한 걸음도 안 함 — 보여 줄 것이 없음
	}

	// ---- 상수 (첫 걸음 값) ----
	const float maxSpeed = kSpeedMargin * kStableCourant * cell / kWaveStep;
	const float speed = std::clamp(rain->waveSpeed, 0.1f, maxSpeed);
	const float courant = speed * kWaveStep / cell;
	std::sort(feet.begin(), feet.end(), [](const WaveFoot& a, const WaveFoot& b) { return a.distance2 < b.distance2; });
	const uint32_t footCount = static_cast<uint32_t>((std::min)(feet.size(), static_cast<size_t>(kMaxRainWaveFeet)));
	RainWaveConstants& c = frame.constants;
	c.grid = XMFLOAT4(m_waveGridMinX, m_waveGridMinZ, cell, static_cast<float>(resolution));
	c.sim = XMFLOAT4(courant * courant, std::pow(0.25f, kWaveStep / halfLife), static_cast<float>(footCount), clear ? 1.0f : 0.0f);
	c.shift[0] = shiftX;   // h[n−1] 쪽 (zw) 은 DispatchRainWaves 가 걸음마다 채움
	c.shift[1] = shiftZ;
	c.shift[2] = 0;
	c.shift[3] = 0;
	for (uint32_t i = 0; i < footCount; ++i)
	{
		c.feet[i] = XMFLOAT4(feet[i].x, feet[i].z, feet[i].radius, feet[i].depth + feet[i].stomp);
		frame.stompDepth[i] = feet[i].stomp;
	}
	frame.stompCount = footCount;
	frame.steps = steps;
	frame.shiftX = shiftX;
	frame.shiftZ = shiftZ;
	frame.clear = clear;
	frame.active = true;
	frame.strength = std::clamp(rain->waveStrength, 0.0f, 4.0f);
	if (steps > 0)
	{
		m_waveHasState = true;
		m_waveTexturesReady = true;   // 이번 프레임 DispatchRainWaves 가 메인 패스 전에 기울기를 씀 (UpdateFrameSet 이 t43 에 꽂음)
		m_waveStepCount += steps;
	}
	frame.active = m_waveTexturesReady;
	m_stats.rainWaves = frame.active;
	m_stats.rainWaveSteps = steps;
	m_stats.rainWaveFeet = footCount;
	m_stats.rainWaveStepTotal = m_waveStepCount;
}

void Renderer::DispatchRainWaves(RHI::CommandList& cmd)
{
	const FrameWave& frame = m_frameWave;
	if (frame.steps > 0)
	{
		const uint32_t groups = (m_waveResolution + 7) / 8;
		const ComputePipelineHandle sim = GetComputePipeline(ComputePass_RainWaveSim);
		const ComputePipelineHandle slope = GetComputePipeline(ComputePass_RainWaveSlope);
		RainWaveConstants constants = frame.constants;
		if (frame.clear)
		{
			// 초기화: 첫 걸음은 h[n]·h[n−1] 을 0 으로 읽어 h[n+1] 을 쓰지만, 둘째 걸음의 h[n−1] 은 지금의 h[n] 텍스처라 (한 번도 안 썼으면 쓰레기)
			// 먼저 0 으로 채움. 셋 (m_waveCurrent + 2) % 3 의 u0 가 h[m_waveCurrent] 임.
			RainWaveConstants zero = constants;
			zero.sim.w = 2.0f;
			m_wavePendingShiftX = m_wavePendingShiftZ = 0;
			m_device->UpdateBuffer(m_waveCB, &zero, sizeof(zero));
			const uint32_t set = (m_waveCurrent + 2) % 3;
			cmd.Barrier(m_waveHeights[set], ResourceState::ShaderResource);
			cmd.Barrier(m_waveHeights[(set + 2) % 3], ResourceState::ShaderResource);
			cmd.Barrier(m_waveHeights[m_waveCurrent], ResourceState::UnorderedAccess);
			cmd.SetComputePipeline(sim);
			cmd.SetComputeResourceSet(kSetRainWave, m_waveSimSets[set]);
			cmd.Dispatch(groups, groups, 1);
			++m_stats.pipelineSwitches;
		}
		for (uint32_t step = 0; step < frame.steps; ++step)
		{
			if (step == 1)
			{
				// 둘째 걸음부터: h[n] 밀어 읽기·초기화 없음, 디딤은 첫 걸음에만
				constants.shift[0] = constants.shift[1] = 0;
				constants.sim.w = 0.0f;
				for (uint32_t i = 0; i < frame.stompCount; ++i)
				{
					constants.feet[i].w -= frame.stompDepth[i];
				}
			}
			// h[n−1] 은 h[n] 보다 한 걸음 먼저 쓰였으므로 그 뒤 격자 이동 (m_wavePendingShift) 까지 더해 밀어 읽음
			constants.shift[2] = constants.shift[0] + m_wavePendingShiftX;
			constants.shift[3] = constants.shift[1] + m_wavePendingShiftZ;
			m_wavePendingShiftX = constants.shift[0];   // 이번 h[n] 이 다음 걸음의 h[n−1]
			m_wavePendingShiftZ = constants.shift[1];
			// 상수를 먼저 올리고 셋을 꽂음 (D3D12 루트 CBV 가 새 주소를 가리키도록)
			m_device->UpdateBuffer(m_waveCB, &constants, sizeof(constants));
			const uint32_t current = m_waveCurrent;
			const uint32_t next = (current + 1) % 3;
			const uint32_t previous = (current + 2) % 3;
			cmd.Barrier(m_waveHeights[current], ResourceState::ShaderResource);
			cmd.Barrier(m_waveHeights[previous], ResourceState::ShaderResource);
			cmd.Barrier(m_waveHeights[next], ResourceState::UnorderedAccess);
			cmd.SetComputePipeline(sim);
			cmd.SetComputeResourceSet(kSetRainWave, m_waveSimSets[current]);
			cmd.Dispatch(groups, groups, 1);
			++m_stats.pipelineSwitches;
			m_waveCurrent = next;
		}
		// 기울기: 최신 높이 → 기울기·높이 (t43)
		cmd.Barrier(m_waveHeights[m_waveCurrent], ResourceState::ShaderResource);
		cmd.Barrier(m_waveSlope, ResourceState::UnorderedAccess);
		cmd.SetComputePipeline(slope);
		cmd.SetComputeResourceSet(kSetRainWave, m_waveSlopeSets[m_waveCurrent]);
		cmd.Dispatch(groups, groups, 1);
		++m_stats.pipelineSwitches;
	}
	cmd.Barrier(m_waveSlope, ResourceState::ShaderResource);   // 프레임 셋 t43 (걸음이 없는 프레임은 지난 프레임 상태 그대로)
}
