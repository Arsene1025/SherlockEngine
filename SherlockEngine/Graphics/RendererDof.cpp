#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Graphics/Mesh.h"
#include "Scene/Scene.h"
#include "Scene/GameObject.h"
#include "Scene/Camera.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <string>

using namespace DirectX;   // 이 파일 안에서만

// 피사계 심도 (Renderer 의 멤버 함수를 파일만 나눠 구현함). 설계: docs/features/dof/dof-plan.html.
//
//   PrepareDof        CPU, 뷰마다: 렌즈 초점 거리 f (카메라 fovY 와 센서 높이에서 계산),
//                     조리개 지름 A = f / N, 목표 초점 거리 (수동·오브젝트), 지수 감쇠 비율 k,
//                     반경 상한을 구해 view.dof 에 담음.
//                     오브젝트에 맞추기를 켰으면 그 오브젝트 앞뒤 끝으로 N 을 정함
//   RenderDof         GPU (ApplyHdrEffects 의 TAA 뒤·모션 블러 앞):
//                     초점 → 준비 → 타일 줄이기·넓히기 → 모으기 → 합성 → hdr 복사
//   EnsureDofTargets  DOF 가 처음 켜질 때 타깃·초점 버퍼·셋을 만듦 (1080p 약 12 MB).
//                     뷰 타깃을 다시 만들면 같이 버림
//
// 셰이더: Shaders/Dof.hlsli, DofFocus·DofPrepare·DofTile·DofGather·DofCompositeComputeShader.hlsl.

namespace
{
	constexpr float kReferenceHeight = 720.0f;   // dofMaxRadius 의 기준 높이 (다른 후처리 반경과 같은 관례)
	constexpr float kAllowedCocDivisor = 720.0f;   // 허용 착란원 지름 = 센서 높이 / 720 (화면 높이 720 분의 1 — 화면에서 약 1 px 지름 @720p)
	constexpr float kMaxRadiusPixels = 64.0f;     // 반경 상한의 상한: 타일 넓히기가 ±4 타일 (64 px) 까지만 봄
	constexpr uint32_t kTileSize = 16;            // Dof.hlsli kDofTileSize

	uint32_t DivUp(uint32_t value, uint32_t divisor) { return (value + divisor - 1) / divisor; }

	// 오브젝트와 그 자식들의 메시 경계를 모아 월드 공간 상자로 만듦.
	// 메시 경계 상자 꼭짓점 8 개를 월드로 옮겨 합침.
	// 스키닝 메시는 조인트마다 그 꼭짓점을 v · Pⱼ · W 로 옮겨 모두 합침:
	// 정점 = Σ wⱼ · (v · Pⱼ) (wⱼ ≥ 0, 합 1) 이고 v 가 바인드 상자 안에 있으면,
	// 각 v · Pⱼ 는 옮긴 상자 안에 있고 가중 평균은 그 상자들의 볼록 껍질 안에 있으므로 넘지 않는 경계가 됨.
	// 팔레트가 단위행렬인 바인드 자세에서는 정확한 상자가 됨.
	// RendererSss.cpp 의 SkinnedBoundingSphere 는 같은 방식을 구로 해서
	// 깊이 범위가 크게 잡혀 dofFitObject 에 쓰기 어려움.
	void AccumulateObjectBounds(const GameObject& object, XMVECTOR& lo, XMVECTOR& hi, bool& any)
	{
		if (const Mesh* mesh = object.GetMesh())
		{
			const XMMATRIX world = object.GetWorldMatrix();
			const Bounds& b = mesh->GetBounds();
			const auto addCorners = [&](const XMMATRIX& m)
			{
				for (int corner = 0; corner < 8; ++corner)
				{
					const XMVECTOR p = XMVectorSet((corner & 1) ? b.max.x : b.min.x, (corner & 2) ? b.max.y : b.min.y, (corner & 4) ? b.max.z : b.min.z, 1.0f);
					const XMVECTOR w = XMVector3TransformCoord(p, m);
					lo = XMVectorMin(lo, w);
					hi = XMVectorMax(hi, w);
				}
			};
			const std::vector<XMFLOAT4X4>& palette = object.GetSkinPalette();
			if (mesh->IsSkinned() && !palette.empty())
			{
				for (const XMFLOAT4X4& joint : palette)
				{
					addCorners(XMLoadFloat4x4(&joint) * world);   // 행 벡터 관례: v · Pⱼ · W
				}
			}
			else
			{
				addCorners(world);   // 정적 메시, 또는 팔레트 없는 스키닝 메시 (단위행렬 = 바인드 자세, 업로드 규칙과 같음)
			}
			any = true;
		}
		for (const GameObject* child : object.GetChildren())
		{
			if (child != nullptr)
			{
				AccumulateObjectBounds(*child, lo, hi, any);
			}
		}
	}

	// 월드 상자 → 이 카메라의 뷰 공간 z 범위와 중심의 z. 꼭짓점 8 개를 뷰로 옮겨 최소·최대.
	bool ObjectViewDepth(const GameObject& object, const Camera& camera, float& centerZ, float& nearZ, float& farZ)
	{
		XMVECTOR lo = XMVectorReplicate(FLT_MAX);
		XMVECTOR hi = XMVectorReplicate(-FLT_MAX);
		bool any = false;
		AccumulateObjectBounds(object, lo, hi, any);
		if (!any) return false;
		const XMMATRIX view = camera.GetViewMatrix();
		XMFLOAT3 l, h;
		XMStoreFloat3(&l, lo);
		XMStoreFloat3(&h, hi);
		nearZ = FLT_MAX;
		farZ = -FLT_MAX;
		for (int corner = 0; corner < 8; ++corner)
		{
			const XMVECTOR p = XMVectorSet((corner & 1) ? h.x : l.x, (corner & 2) ? h.y : l.y, (corner & 4) ? h.z : l.z, 1.0f);
			const float z = XMVectorGetZ(XMVector3TransformCoord(p, view));
			nearZ = (std::min)(nearZ, z);
			farZ = (std::max)(farZ, z);
		}
		const XMVECTOR center = XMVectorScale(XMVectorAdd(lo, hi), 0.5f);
		centerZ = XMVectorGetZ(XMVector3TransformCoord(XMVectorSetW(center, 1.0f), view));
		return true;
	}
}

void Renderer::PrepareDof(const Scene& scene, const Camera& camera, ViewTarget& view, bool mainView)
{
	DofViewState& state = view.dof;
	const PostProcessSettings& post = m_postSettings;
	if (mainView)
	{
		ReadDofFocus();
	}

	// 돌리는가: 설정 + 원근 카메라 + 디버그 뷰 0 (보통) 또는 23 (CoC 색) + 다섯 PSO + 타깃
	bool active = post.dofEnabled && camera.IsUsePerspectiveProjection() && (m_settings.debugView == 0 || m_settings.debugView == 23) && view.IsValid();
	if (active)
	{
		for (uint32_t pass = ComputePass_DofFocus; pass <= ComputePass_DofComposite; ++pass)
		{
			active = active && GetComputePipeline(static_cast<ComputePassId>(pass)).IsValid();
		}
	}
	active = active && EnsureDofTargets(view);
	if (!active)
	{
		state.active = false;
		state.ranLast = false;
		return;
	}

	// ---- 렌즈: f = 0.5 · 센서 높이 / tan(fovY / 2), A = f / N ----
	const float sensorHeight = (std::max)(post.dofSensorHeight, 1.0f) * 0.001f;   // mm → m
	const float focalLength = 0.5f * sensorHeight / std::tan(camera.GetFovY() * 0.5f);
	const float allowedCoc = sensorHeight / kAllowedCocDivisor;                   // 허용 착란원 지름 c (m, 센서 위)
	const float minFocus = focalLength + 0.01f;                                    // S > f (식의 분모) — 셰이더와 같은 하한

	// ---- 목표 초점 거리 (수동·오브젝트). 화면 점은 GPU 가 정함 — 여기서는 하늘뿐일 때 쓰는 대체값으로 수동 거리 ----
	int focusMode = std::clamp(post.dofFocusMode, 0, 2);
	const GameObject* focusObject = nullptr;
	if (!m_settings.dofFocusObjectName.empty())
	{
		for (const auto& object : scene.GetObjects())
		{
			if (object && object->GetName() == m_settings.dofFocusObjectName)
			{
				focusObject = object.get();
				break;
			}
		}
		focusMode = 2;   // --dof-focus-object= 는 오브젝트 방식
	}
	else if (focusMode == 2 && post.dofFocusObject != 0)
	{
		focusObject = scene.FindById(post.dofFocusObject);
	}
	float target = (std::max)(post.dofFocusDistance, minFocus);
	float fStop = std::clamp(post.dofFStop, 0.7f, 32.0f);
	if (focusMode == 2)
	{
		float centerZ = 0.0f, nearZ = 0.0f, farZ = 0.0f;
		if (focusObject != nullptr && ObjectViewDepth(*focusObject, camera, centerZ, nearZ, farZ) && centerZ > minFocus)
		{
			target = centerZ;
			if (post.dofFitObject)
			{
				// 오브젝트 앞뒤 끝 (Dn, Df) 이 피사계 심도 끝이 되게 계산함:
				//   S = 2·Dn·Df / (Dn + Df)                           — 1/Dn + 1/Df = 2/S, f ≪ S 근사
				//   과초점 거리 H = (S·Dn + f·(S − 2·Dn)) / (S − Dn)
				//     — 앞 끝 식 Dn = S(H − f) / (H + S − 2f) 을 H 로 푼 것
				//   N = f² / (c · (H − f))                            — 0.7~32 로 자름
				const float dn = (std::max)(nearZ, minFocus);
				const float df = (std::max)(farZ, dn);
				if (df - dn > 1.0e-3f)
				{
					const float s = 2.0f * dn * df / (dn + df);
					const float hyperFit = (s * dn + focalLength * (s - 2.0f * dn)) / (s - dn);
					if (hyperFit > focalLength)
					{
						fStop = std::clamp(focalLength * focalLength / (allowedCoc * (hyperFit - focalLength)), 0.7f, 32.0f);
					}
					target = (std::max)(s, minFocus);
				}
			}
		}
		else
		{
			focusMode = 0;   // 오브젝트가 없음 (ID 0·지워짐·메시 없음·카메라 뒤) → 수동 거리
		}
	}

	// ---- 지수 감쇠: k = 1 − exp(−dt · 빠르기). 빠르기 0 이나 리셋 (처음·씬 바뀜·지난 프레임에 안 돎·카메라 바뀜) 이면 1 ----
	const float frameDt = m_settings.frameDeltaOverride > 0.0f ? m_settings.frameDeltaOverride : m_frameDeltaTime;
	const bool reset = state.reset || !state.ranLast || state.lastCamera != &camera;
	const float k = (reset || post.dofFocusSpeed <= 0.0f) ? 1.0f : 1.0f - std::exp(-(std::max)(frameDt, 0.0f) * post.dofFocusSpeed);

	const float h = static_cast<float>(view.height);
	const float maxRadius = std::clamp(post.dofMaxRadius * h / kReferenceHeight, 1.0f, kMaxRadiusPixels);
	const float aperture = focalLength / fStop;
	state.lens[0] = aperture;
	state.lens[1] = focalLength;
	state.lens[2] = h / sensorHeight;
	state.lens[3] = maxRadius;
	state.focus[0] = target;
	state.focus[1] = k;
	state.focus[2] = std::clamp(post.dofFocusPointX, 0.0f, 1.0f);
	state.focus[3] = std::clamp(post.dofFocusPointY, 0.0f, 1.0f);
	state.mode[0] = static_cast<float>(focusMode);
	state.mode[1] = static_cast<float>(std::clamp(post.dofRings, 2, 4));
	state.mode[2] = 0.5f * allowedCoc / sensorHeight * h;   // 허용 착란원 반경 (픽셀) = 0.5 · 화면 높이 / 720
	state.mode[3] = 0.0f;
	state.size[0] = static_cast<float>(view.width);
	state.size[1] = h;
	state.size[2] = static_cast<float>(DivUp(view.width, 2));
	state.size[3] = static_cast<float>(DivUp(view.height, 2));
	state.active = true;
	state.ranLast = true;
	state.reset = false;
	state.lastCamera = &camera;

	// ---- 패널·통계: 피사계 심도 끝과 과초점 거리 (화면 점 방식은 GPU 리드백 초점 거리 기준) ----
	const float focusForLimits = focusMode == 1 ? (std::max)(m_dofFocusGpu, minFocus) : target;
	const float hyperfocal = focalLength * focalLength / (fStop * allowedCoc) + focalLength;
	state.fStop = fStop;
	state.focalLength = focalLength;
	state.hyperfocal = hyperfocal;
	state.nearLimit = focusForLimits * (hyperfocal - focalLength) / (hyperfocal + focusForLimits - 2.0f * focalLength);
	state.farLimit = hyperfocal > focusForLimits ? focusForLimits * (hyperfocal - focalLength) / (hyperfocal - focusForLimits) : FLT_MAX;
	if (mainView)
	{
		m_stats.dof = true;
		m_stats.dofFocusTarget = focusMode == 1 ? 0.0f : target;
		m_stats.dofFocusGpu = m_dofFocusGpu;
		m_stats.dofFStop = fStop;
		m_stats.dofFocalLength = focalLength;
		m_stats.dofNearLimit = state.nearLimit;
		m_stats.dofFarLimit = state.farLimit;
		m_stats.dofHyperfocal = hyperfocal;
		m_stats.dofMaxRadius = maxRadius;
	}
	state.mainView = mainView;
}

bool Renderer::EnsureDofTargets(ViewTarget& view)
{
	if (view.HasDof() && view.dofCompositeSet.IsValid() && view.dofCompositeTemp == view.post.temp) return true;
	if (view.dofFailed) return false;
	// 합성 결과를 post.temp 에 쓰고 hdr 로 복사함 (모션 블러와 같은 방식).
	// 블룸 체인은 여기서 만들지 않음 (bloomCount 그대로)
	if (!EnsurePostScratch(view.post, view.hdr, view.width, view.height, true, view.post.bloomCount > 0))
	{
		return false;
	}
	if (view.HasDof())
	{
		return CreateDofCompositeSet(view);   // temp 만 바뀜
	}

	const std::string& base = view.dofName;
	const uint32_t halfW = DivUp(view.width, 2);
	const uint32_t halfH = DivUp(view.height, 2);
	const uint32_t tilesW = DivUp(view.width, kTileSize);
	const uint32_t tilesH = DivUp(view.height, kTileSize);
	const auto makeTexture = [&](TextureHandle& texture, uint32_t width, uint32_t height, Format format, const char* suffix)
	{
		const std::string name = base + suffix;
		texture = m_device->CreateTexture(TextureDesc{
			.width = width,
			.height = height,
			.format = format,
			.mipLevels = 1,
			.bindFlags = TextureBind_ShaderResource | TextureBind_UnorderedAccess,
			.debugName = name.c_str(),
		});
		return texture.IsValid();
	};
	bool ok = makeTexture(view.dofHalf, halfW, halfH, Format::R16G16B16A16_FLOAT, "_DofHalf") &&
			  makeTexture(view.dofTile[0], tilesW, tilesH, Format::R16G16_FLOAT, "_DofTile") &&
			  makeTexture(view.dofTile[1], tilesW, tilesH, Format::R16G16_FLOAT, "_DofTileDilated") &&
			  makeTexture(view.dofNear, halfW, halfH, Format::R16G16B16A16_FLOAT, "_DofNear") &&
			  makeTexture(view.dofFar, halfW, halfH, Format::R16G16B16A16_FLOAT, "_DofFar");
	if (ok)
	{
		const std::string name = base + "_DofFocus";
		view.dofFocus = m_device->CreateBuffer(BufferDesc{ .size = 16, .usage = BufferUsage::Default, .bindFlags = BufferBind_ShaderResource | BufferBind_UnorderedAccess, .stride = 16, .debugName = name.c_str() });
		ok = view.dofFocus.IsValid();
	}
	const auto makeSet = [&](ResourceSetHandle& set, LayoutId layout, std::initializer_list<ResourceBinding> bindings, const char* suffix)
	{
		const std::string name = "Set" + std::string(suffix) + "_" + base;
		ResourceSetDesc desc{ .layout = m_layouts[layout], .debugName = name.c_str() };
		uint32_t i = 0;
		for (const ResourceBinding& binding : bindings)
		{
			desc.bindings[i++] = binding;
		}
		set = m_device->CreateResourceSet(desc);
		return set.IsValid();
	};
	// 순서 = CreateLayouts 의 Layout_Dof* 슬롯 순서
	ok = ok && makeSet(view.dofFocusSet, Layout_DofFocus, { { .buffer = m_perFrameCB }, { .buffer = m_dofCB }, { .texture = view.depth }, { .buffer = view.dofFocus } }, "_DofFocus");
	ok = ok && makeSet(view.dofPrepareSet, Layout_DofPrepare, { { .buffer = m_perFrameCB }, { .buffer = m_dofCB }, { .texture = view.hdr }, { .texture = view.depth }, { .buffer = view.dofFocus }, { .texture = view.dofHalf } }, "_DofPrepare");
	ok = ok && makeSet(view.dofTileSets[0], Layout_DofTile, { { .buffer = m_dofCB }, { .texture = view.dofHalf }, { .texture = view.dofTile[0] } }, "_DofTileReduce");
	ok = ok && makeSet(view.dofTileSets[1], Layout_DofTile, { { .buffer = m_dofCB }, { .texture = view.dofTile[0] }, { .texture = view.dofTile[1] } }, "_DofTileDilate");
	ok = ok && makeSet(view.dofGatherSet, Layout_DofGather, { { .buffer = m_dofCB }, { .texture = view.dofHalf }, { .texture = view.dofTile[1] }, { .texture = view.dofNear }, { .texture = view.dofFar } }, "_DofGather");
	ok = ok && CreateDofCompositeSet(view);
	if (!ok)
	{
		Log::Error("피사계 심도 타깃 생성 실패 (%s). 이 뷰는 DOF 없이 그림.", base.c_str());
		DestroyDofTargets(view);
		view.dofFailed = true;
		return false;
	}
	view.dof.reset = true;   // 새 초점 버퍼 — 값이 정해져 있지 않음
	Log::Info("피사계 심도 타깃 생성 (%s, %ux%u, 반해상도 %ux%u, 타일 %ux%u)", base.c_str(), view.width, view.height, halfW, halfH, tilesW, tilesH);
	return true;
}

bool Renderer::CreateDofCompositeSet(ViewTarget& view)
{
	if (view.dofCompositeSet.IsValid())
	{
		m_device->DestroyResourceSet(view.dofCompositeSet);
	}
	view.dofCompositeSet = ResourceSetHandle{};
	view.dofCompositeTemp = TextureHandle{};
	if (!view.post.temp.IsValid()) return false;
	const std::string name = "Set_DofComposite_" + view.dofName;
	view.dofCompositeSet = m_device->CreateResourceSet(ResourceSetDesc{
		.layout = m_layouts[Layout_DofComposite],
		.bindings = { { .buffer = m_perFrameCB }, { .buffer = m_dofCB }, { .texture = view.hdr }, { .texture = view.depth }, { .texture = view.dofNear }, { .texture = view.dofFar },
					  { .buffer = view.dofFocus }, { .texture = view.post.temp } },
		.debugName = name.c_str(),
	});
	if (!view.dofCompositeSet.IsValid()) return false;
	view.dofCompositeTemp = view.post.temp;
	return true;
}

void Renderer::DestroyDofTargets(ViewTarget& view)
{
	if (m_device == nullptr) return;
	for (ResourceSetHandle* set : { &view.dofFocusSet, &view.dofPrepareSet, &view.dofTileSets[0], &view.dofTileSets[1], &view.dofGatherSet, &view.dofCompositeSet })
	{
		if (set->IsValid())
		{
			m_device->DestroyResourceSet(*set);
		}
		*set = ResourceSetHandle{};
	}
	for (TextureHandle* texture : { &view.dofHalf, &view.dofTile[0], &view.dofTile[1], &view.dofNear, &view.dofFar })
	{
		if (texture->IsValid())
		{
			m_device->DestroyTexture(*texture);
		}
		*texture = TextureHandle{};
	}
	if (view.dofFocus.IsValid())
	{
		m_device->DestroyBuffer(view.dofFocus);
	}
	view.dofFocus = BufferHandle{};
	view.dofCompositeTemp = TextureHandle{};
	view.dof.active = false;
	view.dof.ranLast = false;
	view.dof.reset = true;
}

void Renderer::UploadDofConstants(const DofViewState& state, float passMode)
{
	DofConstants constants = {};
	constants.lens = XMFLOAT4(state.lens[0], state.lens[1], state.lens[2], state.lens[3]);
	constants.focus = XMFLOAT4(state.focus[0], state.focus[1], state.focus[2], state.focus[3]);
	constants.mode = XMFLOAT4(state.mode[0], state.mode[1], state.mode[2], passMode);
	constants.size = XMFLOAT4(state.size[0], state.size[1], state.size[2], state.size[3]);
	m_device->UpdateBuffer(m_dofCB, &constants, sizeof(constants));
}

void Renderer::RenderDof(RHI::CommandList& cmd, ViewTarget& view)
{
	const DofViewState& state = view.dof;
	if (!state.active || !view.HasDof() || !view.dofCompositeSet.IsValid()) return;
	const bool debugCoc = m_settings.debugView == 23;
	const uint32_t width = view.width;
	const uint32_t height = view.height;
	const uint32_t halfW = DivUp(width, 2);
	const uint32_t halfH = DivUp(height, 2);
	const uint32_t tilesW = DivUp(width, kTileSize);
	const uint32_t tilesH = DivUp(height, kTileSize);

	// 디스패치 하나: 상수를 먼저 올리고 셋을 꽂음 (D3D12 루트 CBV 가 새 주소를 가리키도록).
	const auto dispatch = [&](ComputePassId pass, ResourceSetHandle set, float passMode, uint32_t groupsX, uint32_t groupsY, const char* name)
	{
		GpuProfileScope gpuScope(cmd, name);
		UploadDofConstants(state, passMode);
		cmd.SetComputePipeline(GetComputePipeline(pass));
		cmd.SetComputeResourceSet(kSetDof, set);
		cmd.Dispatch(groupsX, groupsY, 1);
		++m_stats.pipelineSwitches;
	};

	// ① 초점: 버퍼 → UnorderedAccess (D3D12 에서 버퍼 상태는 프레임마다 Common 으로 돌아감), 다 쓰면 ShaderResource
	cmd.Barrier(view.dofFocus, ResourceState::UnorderedAccess);
	dispatch(ComputePass_DofFocus, view.dofFocusSet, 0.0f, 1, 1, "DofFocus");
	if (state.mainView && m_dofReadback[0].IsValid())
	{
		// 리드백 (통계·로그 dofFocus=): 아직 읽지 않은 슬롯이면 이번 프레임은 건너뜀
		// (ReadDofFocus 가 몇 프레임 뒤에 읽음)
		const uint32_t slot = m_dofReadbackCursor;
		if (!m_dofReadbackPending[slot])
		{
			cmd.Barrier(view.dofFocus, ResourceState::Common);
			cmd.CopyBuffer(m_dofReadback[slot], view.dofFocus);
			m_dofReadbackPending[slot] = true;
			m_dofReadbackFrame[slot] = m_dofFrame;
			m_dofReadbackCursor = (slot + 1) % kDofReadbackSlots;
		}
	}
	cmd.Barrier(view.dofFocus, ResourceState::ShaderResource);

	if (!debugCoc)
	{
		// ② 준비: hdr·깊이 → 반해상도 색 + CoC
		cmd.Barrier(view.dofHalf, ResourceState::UnorderedAccess);
		dispatch(ComputePass_DofPrepare, view.dofPrepareSet, 0.0f, DivUp(halfW, 8), DivUp(halfH, 8), "DofPrepare");
		cmd.Barrier(view.dofHalf, ResourceState::ShaderResource);
		// ③ 타일: 줄이기 (반해상도 → 타일) → 넓히기 (타일 → 넓힌 타일)
		cmd.Barrier(view.dofTile[0], ResourceState::UnorderedAccess);
		dispatch(ComputePass_DofTile, view.dofTileSets[0], 0.0f, DivUp(tilesW, 8), DivUp(tilesH, 8), "DofTileReduce");
		cmd.Barrier(view.dofTile[0], ResourceState::ShaderResource);
		cmd.Barrier(view.dofTile[1], ResourceState::UnorderedAccess);
		dispatch(ComputePass_DofTile, view.dofTileSets[1], 1.0f, DivUp(tilesW, 8), DivUp(tilesH, 8), "DofTileDilate");
		cmd.Barrier(view.dofTile[1], ResourceState::ShaderResource);
		// ④ 모으기: 앞·뒤 필드
		cmd.Barrier(view.dofNear, ResourceState::UnorderedAccess);
		cmd.Barrier(view.dofFar, ResourceState::UnorderedAccess);
		dispatch(ComputePass_DofGather, view.dofGatherSet, 0.0f, DivUp(halfW, 8), DivUp(halfH, 8), "DofGather");
		cmd.Barrier(view.dofNear, ResourceState::ShaderResource);
		cmd.Barrier(view.dofFar, ResourceState::ShaderResource);
	}
	else
	{
		// 디버그 뷰 23: 합성 셋이 앞·뒤 필드를 꽂으므로 ShaderResource 로 둠 (처음 만든 직후에는 한 번도 쓰지 않은 상태)
		cmd.Barrier(view.dofNear, ResourceState::ShaderResource);
		cmd.Barrier(view.dofFar, ResourceState::ShaderResource);
	}

	// ⑤ 합성 → post.temp, 그 다음 temp → hdr 복사 (PS_Post 모드 0, 모션 블러와 같음)
	cmd.Barrier(view.post.temp, ResourceState::UnorderedAccess);
	dispatch(ComputePass_DofComposite, view.dofCompositeSet, 0.0f, DivUp(width, 8), DivUp(height, 8), "DofComposite");
	cmd.Barrier(view.post.temp, ResourceState::ShaderResource);
	PostParamsConstants params = {};
	params.view = XMFLOAT4(static_cast<float>(width), static_cast<float>(height), static_cast<float>(width), static_cast<float>(height));
	params.pass = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);   // 모드 0: 복사
	UploadPostParams(params);
	RenderPostPass(cmd, PostPassDesc{
							.pipeline = GetPostPipeline(false),
							.input = view.post.tempSet,
							.output = view.hdr,
							.outputAfter = ResourceState::ShaderResource,
							.load = LoadOp::DontCare,
							.debugName = "DofCopy",
						});
}

void Renderer::ReadDofFocus()
{
	// 복사한 순서대로 (가장 오래된 슬롯부터) 읽을 수 있는 만큼 읽음.
	// kFrameCount 프레임이 지난 복사만 — D3D12 는 BeginFrame 이 그 프레임을 이미 기다렸음.
	// D3D11 은 끝나지 않았으면 false — 그 슬롯과 뒤의 슬롯은 다음 프레임에 다시 봄 (ReadGpuClusterStats 와 같음).
	++m_dofFrame;
	if (!m_dofReadback[0].IsValid())
	{
		for (uint32_t i = 0; i < kDofReadbackSlots; ++i)
		{
			m_dofReadback[i] = m_device->CreateBuffer(BufferDesc{ .size = 16, .usage = BufferUsage::Staging, .bindFlags = 0, .stride = 16, .debugName = "RB_DofFocus" });
		}
	}
	for (uint32_t k = 0; k < kDofReadbackSlots; ++k)
	{
		const uint32_t slot = (m_dofReadbackCursor + k) % kDofReadbackSlots;
		if (!m_dofReadbackPending[slot]) continue;
		if (m_dofFrame - m_dofReadbackFrame[slot] < kFrameCount) break;
		float values[4] = {};
		if (!m_device->ReadStagingBuffer(m_dofReadback[slot], values, sizeof(values))) break;
		m_dofFocusGpu = values[0];
		m_dofReadbackPending[slot] = false;
	}
}
