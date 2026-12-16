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
#include "Scene/ReflectionProbe.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

// 로컬 리플렉션 프로브 (Renderer 의 멤버 함수를 파일만 나눠 구현함).
// 설계: docs/features/puddle-water/reflection-probe-plan.html (3장·4.3~4.6).
//
// 반사 사슬 SSR → 프로브 → 하늘 의 가운데 단계. 프레임 안에서:
//   Prepare        PrepareReflectionProbes: ReflectionProbe 를 모아 상자 부피 순으로 정렬,
//                  앞 kMaxReflectionProbes 개에 배열 번호를 배정함.
//                  찍힌 것만 b0 probeParams·probeData 로 넘기고 (m_frameProbes), 다시 찍을 프로브 하나를 고름.
//   메인·미리보기  재질 PS 의 환경 반사 (Shading.hlsli → ReflectionProbe.hlsli) 가
//                  t47 을 박스 투영으로 읽어 하늘 몫을 바꿈.
//   프레임 끝      CaptureReflectionProbe: 고른 프로브의 6 면을 캡처 뷰 (kProbeResolution²) 에 그림
//                  → ProbeCopy (원본 큐브의 모든 밉, 하늘 마스크)
//                  → ProbePrefilter (배열의 그 프로브 6 면, 밉마다 GGX). 결과는 다음 프레임부터 보임.
// 프로브가 하나도 없으면 큰 텍스처를 만들지 않고 b0 프로브 수를 0 으로 둠 —
// 셰이더가 t47 을 읽지 않아 예전과 같은 화면임.

using namespace DirectX;
using namespace RHI;

namespace
{
	constexpr float kFaceNear = 0.05f;          // 면 카메라 근평면 (m)
	constexpr float kFaceFar = 1000.0f;         // 면 카메라 원평면 (m) — Camera 기본값과 같음
	constexpr float kMovedEpsilon = 1e-4f;      // 찍은 자리에서 이만큼 (m) 움직이면 다시 찍음

	// 면 순서·방향·위 벡터 = D3D 큐브 관례 (RendererShadow.cpp ComputePointFaceViewProj 와 같은 표).
	// 이 방향으로 그린 화면의 픽셀 (x, y) 가 그대로 큐브 면 텍셀 (x, y) 임
	// (ProbePrefilterComputeShader.hlsl FaceDirection 과 짝).
	const XMFLOAT3 kFaceLook[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	const XMFLOAT3 kFaceUp[6] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };

	struct ProbeCandidate
	{
		uint64_t id = 0;
		const ReflectionProbe* component = nullptr;
		ReflectionProbe::Volume volume = {};
		float boxVolume = 0.0f;
	};

	bool Moved(const XMFLOAT3& a, const XMFLOAT3& b)
	{
		return std::fabs(a.x - b.x) > kMovedEpsilon || std::fabs(a.y - b.y) > kMovedEpsilon || std::fabs(a.z - b.z) > kMovedEpsilon;
	}
}

bool Renderer::CreateProbeEmptyArray()
{
	// 프로브가 없을 때 t47 에 꽂는 1² 큐브 하나짜리 배열.
	// probeParams.x = 0 이라 읽지 않지만 D3D12 테이블에 유효한 뷰가 있어야 함.
	const uint16_t zero[4] = { 0, 0, 0, 0 };   // RGBA16F 0
	TextureSubresource faces[6];
	for (TextureSubresource& face : faces)
	{
		face = TextureSubresource{ .data = zero, .rowPitch = sizeof(zero) };
	}
	m_probeEmptyArray = m_device->CreateTexture(TextureDesc{
		.dimension = TextureDimension::TextureCubeArray,
		.width = 1,
		.height = 1,
		.format = Format::R16G16B16A16_FLOAT,
		.mipLevels = 1,
		.bindFlags = TextureBind_ShaderResource,
		.debugName = "ReflectionProbeEmpty",
		.arraySize = 1,
	}, faces);
	if (!m_probeEmptyArray.IsValid())
	{
		Log::Error("Renderer::Initialize : 빈 반사 프로브 배열 생성 실패.");
		return false;
	}
	return true;
}

TextureHandle Renderer::ProbeArrayForFrameSet() const
{
	return m_probeArray.IsValid() ? m_probeArray : m_probeEmptyArray;
}

bool Renderer::EnsureProbeTargets()
{
	if (m_probeArray.IsValid()) return true;
	if (m_probeFailed) return false;
	DestroyProbeTargets();

	bool ok = CreateViewTarget(m_probeView, kProbeResolution, kProbeResolution, false, "ProbeCapture");
	m_probeView.probeCapture = true;
	if (ok)
	{
		m_probeRadiance = m_device->CreateTexture(TextureDesc{
			.dimension = TextureDimension::TextureCube,
			.width = kProbeResolution,
			.height = kProbeResolution,
			.format = Format::R16G16B16A16_FLOAT,
			.mipLevels = kProbeMips,
			.bindFlags = TextureBind_ShaderResource | TextureBind_UnorderedAccess,
			.debugName = "ReflectionProbeRadiance",
		});
		m_probeArray = m_device->CreateTexture(TextureDesc{
			.dimension = TextureDimension::TextureCubeArray,
			.width = kProbeResolution,
			.height = kProbeResolution,
			.format = Format::R16G16B16A16_FLOAT,
			.mipLevels = kProbeMips,
			.bindFlags = TextureBind_ShaderResource | TextureBind_UnorderedAccess,
			.debugName = "ReflectionProbeArray",
			.arraySize = kMaxReflectionProbes,
		});
		ok = m_probeRadiance.IsValid() && m_probeArray.IsValid();
	}
	for (uint32_t mip = 0; mip < kProbeMips && ok; ++mip)
	{
		// 순서 = CreateLayouts 의 Layout_ProbeCopy: b4, t0 캡처 hdr, t1 캡처 깊이, u0 원본 큐브의 이 밉
		const std::string copyName = "Set_ProbeCopy" + std::to_string(mip);
		m_probeCopySets[mip] = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_ProbeCopy],
			.bindings = { { .buffer = m_probeCB }, { .texture = m_probeView.hdr }, { .texture = m_probeView.depth },
						  { .texture = m_probeRadiance, .mip = static_cast<uint8_t>(mip) } },
			.debugName = copyName.c_str(),
		});
		// Layout_ProbePrefilter: b4, t0 원본 큐브 (모든 밉), s0 선형 Clamp, u0 배열의 이 밉
		const std::string prefilterName = "Set_ProbePrefilter" + std::to_string(mip);
		m_probePrefilterSets[mip] = m_device->CreateResourceSet(ResourceSetDesc{
			.layout = m_layouts[Layout_ProbePrefilter],
			.bindings = { { .buffer = m_probeCB }, { .texture = m_probeRadiance }, { .sampler = GetSampler(SamplerPreset::LinearClamp) },
						  { .texture = m_probeArray, .mip = static_cast<uint8_t>(mip) } },
			.debugName = prefilterName.c_str(),
		});
		ok = m_probeCopySets[mip].IsValid() && m_probePrefilterSets[mip].IsValid();
	}
	if (!ok)
	{
		Log::Error("반사 프로브: 텍스처·셋 생성 실패. 프로브 없이 그림.");
		DestroyProbeTargets();
		m_probeFailed = true;
		return false;
	}
	Log::Info("반사 프로브 텍스처 생성 (%u², 밉 %u, 큐브 배열 %u 개 + 원본 큐브 + 캡처 뷰)", kProbeResolution, kProbeMips, kMaxReflectionProbes);
	return true;
}

void Renderer::DestroyProbeTargets()
{
	if (m_device == nullptr) return;
	for (uint32_t mip = 0; mip < kProbeMips; ++mip)
	{
		m_device->DestroyResourceSet(m_probeCopySets[mip]);
		m_device->DestroyResourceSet(m_probePrefilterSets[mip]);
		m_probeCopySets[mip] = ResourceSetHandle{};
		m_probePrefilterSets[mip] = ResourceSetHandle{};
	}
	m_device->DestroyTexture(m_probeRadiance);
	m_device->DestroyTexture(m_probeArray);
	m_probeRadiance = m_probeArray = TextureHandle{};
	DestroyViewTarget(m_probeView);
	m_probeStates.clear();   // 배열이 없어졌으니 찍힌 것도 없음
}

void Renderer::PrepareReflectionProbes(const Scene& scene)
{
	FrameProbes& frame = m_frameProbes;
	frame.count = 0;
	frame.captureId = 0;
	frame.captureComponent = nullptr;
	m_stats.probes = 0;
	m_stats.probeCaptured = false;
	m_stats.probeCaptureTotal = m_probeCaptureCount;
	if (!m_settings.reflectionProbes) return;

	// 모으기 (켜진 컴포넌트만). 상자 부피가 작은 순 — 작은 방 안의 프로브가 바깥의 큰 프로브보다 앞섬 (계획 3.5)
	static std::vector<ProbeCandidate> candidates;
	candidates.clear();
	for (const auto& objectPtr : scene.GetObjects())
	{
		const ReflectionProbe* probe = objectPtr->GetBehaviour<ReflectionProbe>();
		if (probe == nullptr || !probe->enabled) continue;
		ProbeCandidate candidate;
		candidate.id = objectPtr->GetId();
		candidate.component = probe;
		candidate.volume = probe->ComputeVolume(*objectPtr);
		const XMFLOAT3& lo = candidate.volume.boxMin;
		const XMFLOAT3& hi = candidate.volume.boxMax;
		candidate.boxVolume = (hi.x - lo.x) * (hi.y - lo.y) * (hi.z - lo.z);
		candidates.push_back(candidate);
	}
	if (candidates.empty())
	{
		m_probeStates.clear();
		return;
	}
	std::stable_sort(candidates.begin(), candidates.end(), [](const ProbeCandidate& a, const ProbeCandidate& b) { return a.boxVolume < b.boxVolume; });
	if (candidates.size() > kMaxReflectionProbes)
	{
		static bool warned = false;
		if (!warned)
		{
			Log::Warn("반사 프로브가 %zu 개 — 상자가 작은 %u 개만 씀.", candidates.size(), kMaxReflectionProbes);
			warned = true;
		}
		candidates.resize(kMaxReflectionProbes);
	}
	if (!EnsureProbeTargets()) return;

	// 이번에 쓰지 않는 프로브의 상태를 버림 (칸을 돌려받음)
	++m_probeFrame;
	for (const ProbeCandidate& candidate : candidates)
	{
		auto found = m_probeStates.find(candidate.id);
		if (found != m_probeStates.end()) found->second.seenFrame = m_probeFrame;
	}
	for (auto it = m_probeStates.begin(); it != m_probeStates.end();)
	{
		it = it->second.seenFrame == m_probeFrame ? std::next(it) : m_probeStates.erase(it);
	}

	// 칸 배정: 이미 칸이 있는 프로브는 그대로, 새 프로브는 빈 칸
	bool slotUsed[kMaxReflectionProbes] = {};
	for (const auto& [id, state] : m_probeStates)
	{
		slotUsed[state.slot] = true;
	}
	for (const ProbeCandidate& candidate : candidates)
	{
		if (m_probeStates.count(candidate.id) != 0) continue;
		ProbeState state;
		state.component = candidate.component;
		state.seenFrame = m_probeFrame;
		for (uint32_t slot = 0; slot < kMaxReflectionProbes; ++slot)
		{
			if (!slotUsed[slot])
			{
				state.slot = slot;
				slotUsed[slot] = true;
				break;
			}
		}
		m_probeStates.emplace(candidate.id, state);
	}

	// 디버그 뷰가 화면을 진단 색으로 바꾸는 프레임은 찍지 않고 미룸 (계획 4.4).
	// 캡처 뷰의 b0 는 디버그 뷰 0 으로 올리지만 (셰이더 쪽),
	// C++ 쪽 분기까지 다 막았는지 장담할 수 없어 0 과 프로브를 보려는 24 (SSR 신뢰도)·26 (프로브) 에서만 찍음.
	const bool canCapture = m_settings.debugView == 0 || m_settings.debugView == 24 || m_settings.debugView == 26;

	for (const ProbeCandidate& candidate : candidates)
	{
		ProbeState& state = m_probeStates[candidate.id];
		const ReflectionProbe::Volume& v = candidate.volume;
		const bool stale = !state.captured || state.component != candidate.component || Moved(state.capturedPosition, v.capture) ||
			state.capturedRequest != candidate.component->captureRequest || m_settings.probeRecaptureEveryFrame;
		if (stale && canCapture && frame.captureId == 0)
		{
			frame.captureId = candidate.id;
			frame.capturePosition = v.capture;
			frame.captureSlot = state.slot;
			frame.captureRequest = candidate.component->captureRequest;
			frame.captureComponent = candidate.component;
		}
		if (!state.captured) continue;   // 찍힌 적 없는 프로브는 b0 에 넣지 않음 (첫 프레임은 하늘 반사 그대로)
		// 옮긴 프로브는 다시 찍을 때까지 이전에 찍은 자리로 투영 (배열에 든 그림이 그 자리 것)
		const uint32_t i = frame.count++;
		frame.data[3 * i + 0] = XMFLOAT4(v.boxMin.x, v.boxMin.y, v.boxMin.z, v.blendDistance);
		frame.data[3 * i + 1] = XMFLOAT4(v.boxMax.x, v.boxMax.y, v.boxMax.z, v.intensity);
		frame.data[3 * i + 2] = XMFLOAT4(state.capturedPosition.x, state.capturedPosition.y, state.capturedPosition.z, static_cast<float>(state.slot));
	}
	m_stats.probes = frame.count;
}

void Renderer::CaptureReflectionProbe(CommandList& cmd, const Scene& scene, float totalTime)
{
	FrameProbes& frame = m_frameProbes;
	if (frame.captureId == 0 || !m_probeArray.IsValid() || !m_probeView.IsValid()) return;
	const ComputePipelineHandle copy = GetComputePipeline(ComputePass_ProbeCopy);
	const ComputePipelineHandle prefilter = GetComputePipeline(ComputePass_ProbePrefilter);
	if (!copy.IsValid() || !prefilter.IsValid()) return;

	Camera faceCamera;
	faceCamera.SetLens(XM_PIDIV2, 1.0f, kFaceNear, kFaceFar);
	faceCamera.SetPosition(frame.capturePosition);

	// 면 6 장: 캡처 뷰에 그림 → 원본 큐브의 그 면, 모든 밉 (블록 평균)
	m_probeCaptureActive = true;   // DrawItems 가 스키닝 메시를 건너뜀
	for (uint32_t face = 0; face < 6; ++face)
	{
		const XMVECTOR look = XMLoadFloat3(&kFaceLook[face]);
		const XMVECTOR up = XMLoadFloat3(&kFaceUp[face]);
		XMMATRIX rotation;
		rotation.r[0] = XMVector3Cross(up, look);   // 오른쪽 (LH)
		rotation.r[1] = up;
		rotation.r[2] = look;
		rotation.r[3] = XMVectorSet(0.0f, 0.0f, 0.0f, 1.0f);
		faceCamera.SetRotation(rotation);

		UploadPerFrameConstants(faceCamera, m_probeView, totalTime, false);   // probeCapture: 지터·클러스터·SSAO·프로브 0
		RenderScenePass(cmd, scene, m_probeView, faceCamera, "ProbeCapture", 1);

		GpuProfileScope copyScope(cmd, "ProbeCopy");
		cmd.Barrier(m_probeView.hdr, ResourceState::ShaderResource);
		cmd.Barrier(m_probeView.depth, ResourceState::DepthRead);
		cmd.Barrier(m_probeRadiance, ResourceState::UnorderedAccess);
		cmd.SetComputePipeline(copy);
		for (uint32_t mip = 0; mip < kProbeMips; ++mip)
		{
			const uint32_t size = kProbeResolution >> mip;
			ProbeConstants constants = {};
			constants.face = face;
			constants.mip = mip;
			constants.size = size;
			constants.firstSlice = 1u << mip;   // 복사: 블록 한 변
			m_device->UpdateBuffer(m_probeCB, &constants, sizeof(constants));
			cmd.SetComputeResourceSet(kSetProbe, m_probeCopySets[mip]);
			// 블록 ≤ 4 는 스레드 하나가 텍셀 하나 (8×8 그룹),
			// 블록 ≥ 8 은 그룹 하나가 텍셀 하나 (ProbeCopyComputeShader.hlsl)
			const uint32_t groups = constants.firstSlice <= 4 ? (size + 7) / 8 : size;
			cmd.Dispatch(groups, groups, 1);
		}
	}
	m_probeCaptureActive = false;

	// 프리필터: 원본 큐브 → 배열의 이 프로브 6 면, 밉마다
	{
		GpuProfileScope prefilterScope(cmd, "ProbePrefilter");
		cmd.Barrier(m_probeRadiance, ResourceState::ShaderResource);
		cmd.Barrier(m_probeArray, ResourceState::UnorderedAccess);   // D3D11: 프레임 셋 t47 SRV 를 풂 (D3D11CommandList::Barrier)
		cmd.SetComputePipeline(prefilter);
		const float sourceTexelSolidAngle = 4.0f * XM_PI / (6.0f * static_cast<float>(kProbeResolution * kProbeResolution));
		for (uint32_t mip = 0; mip < kProbeMips; ++mip)
		{
			const uint32_t size = kProbeResolution >> mip;
			ProbeConstants constants = {};
			constants.mip = mip;
			constants.size = size;
			constants.firstSlice = 6 * frame.captureSlot;
			constants.roughness = static_cast<float>(mip) / static_cast<float>(kProbeMips - 1);
			constants.sampleCount = static_cast<float>(kProbeSamples);
			constants.sourceTexelSolidAngle = sourceTexelSolidAngle;
			constants.sourceMaxLod = static_cast<float>(kProbeMips - 1);
			m_device->UpdateBuffer(m_probeCB, &constants, sizeof(constants));
			cmd.SetComputeResourceSet(kSetProbe, m_probePrefilterSets[mip]);
			const uint32_t groups = (size + 7) / 8;
			cmd.Dispatch(groups, groups, 6);
		}
		cmd.Barrier(m_probeArray, ResourceState::ShaderResource);   // 다음 프레임 프레임 셋 t47
	}

	auto found = m_probeStates.find(frame.captureId);
	if (found != m_probeStates.end())
	{
		ProbeState& state = found->second;
		state.captured = true;
		state.component = frame.captureComponent;
		state.capturedPosition = frame.capturePosition;
		state.capturedRequest = frame.captureRequest;
	}
	++m_probeCaptureCount;
	m_stats.probeCaptured = true;
	m_stats.probeCaptureTotal = m_probeCaptureCount;
	if (m_settings.probeRecaptureEveryFrame && m_probeCaptureCount > 1) return;   // 측정 모드는 첫 번만 로그
	Log::Info("프로브 캡처: 오브젝트 %llu, 자리 (%.2f, %.2f, %.2f), 칸 %u (누적 %llu 번)", static_cast<unsigned long long>(frame.captureId),
		frame.capturePosition.x, frame.capturePosition.y, frame.capturePosition.z, frame.captureSlot, static_cast<unsigned long long>(m_probeCaptureCount));
}
