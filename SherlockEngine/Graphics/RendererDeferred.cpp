#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "Graphics/ShaderConstants.h"
#include "Scene/Scene.h"
#include "Core/Log.h"
#include "Core/Profiler.h"
#include <string>

// 디퍼드 셰이딩 (2단계, Renderer 의 멤버 함수를 파일만 나눠 구현함). 설계와 읽는 순서:
// docs/features/deferred-clustered-ssao/deferred-clustered-ssao-record.html.
//
// 디퍼드 프레임의 씬 패스 (RenderDeferredScene):
//   1. GBuffer        view.hdr (발광) + GB0~GB3 + 속도 + GB4 + 깊이에 deferred 항목을 그림.
//                     조명은 계산하지 않음
//   2. (배리어)       G-buffer → ShaderResource, 깊이 → DepthRead (라이팅·SSAO 가 SRV 로 읽음)
//   3. Ssao           (켜져 있으면) 깊이·노멀 → ssaoRaw → 블러 → ssaoBlur (RendererSsao.cpp)
//   4. DeferredLight  풀스크린 삼각형 하나.
//                     픽셀마다 G-buffer → SurfaceData → 포워드와 같은 조명 함수 → view.hdr 에 가산
//                     (피부 SSS 블러, 화면 공간 반사 — 켜져 있으면. RendererSss.cpp, RendererSsr.cpp)
//   5. Forward        깊이 → DepthWrite. G-buffer 에 못 담는 불투명(unlit·투과·코팅 노멀 맵) → 하늘 → 블렌딩 (먼 것부터)
// 뒤의 파티클·디버그 선 패스(RenderScenePass)는 포워드 경로와 같은 상태(hdr RenderTarget, depth DepthWrite)에서 이어받음.
//
// 포워드와 디퍼드가 같은 재질 함수(MaterialSurface.hlsli)와 조명 함수(Shading.hlsli)를 써서,
// 두 경로의 화면 차이는 G-buffer 양자화(8비트 albedo·F0·거칠기, FP16 옥타헤드럴 노멀)와
// 깊이에서 복원한 위치의 오차만 남음. 측정: 재질 디버그 뷰는 최대 1, 조명 화면은 대부분 3 이하.
// 그림자 계수가 픽셀마다 급변하는 곳(노멀 맵이 옮긴 지역광 그림자 무늬)에서는
// 복원 위치의 미세한 차이로 비교 결과가 뒤집히는 픽셀이 드문드문 생김 (기록 문서의 검증 절).

namespace
{
	// G-buffer 포맷 (Shaders/GBuffer.hlsli 의 배치 표와 같아야 함).
	// 이 배열의 [0]~[3] 은 MRT [1]~[4] (GB0~GB3), [4] 는 MRT [6] (GB4) 임.
	// MRT [0] 은 view.hdr (발광), [5] 는 view.velocity (kVelocityFormat).
	// GB4 를 속도 뒤에 둔 것은 기존 MRT 번호 (SV_Target0~5) 를 그대로 두기 위해서임
	// (캐릭터 재질, docs/features/character-materials/character-materials-plan.html).
	constexpr uint32_t kGBufferCount = 5;
	constexpr Format kGBufferFormats[kGBufferCount] = {
		Format::R8G8B8A8_UNORM_SRGB,   // GB0 albedo + AO
		Format::R16G16B16A16_FLOAT,    // GB1 옥타헤드럴 노멀 둘
		Format::R8G8B8A8_UNORM_SRGB,   // GB2 F0 + 거칠기
		Format::R8G8B8A8_UNORM,        // GB3 금속성·F90·코팅·코팅 거칠기
		Format::R8G8B8A8_UNORM,        // GB4 셰이딩 모델·SSS 세기
	};
	constexpr const char* kGBufferNames[kGBufferCount] = { "_GB0_AlbedoAO", "_GB1_Normals", "_GB2_F0Rough", "_GB3_MetalF90Coat", "_GB4_ShadingModel" };
}

Format Renderer::GBufferFormat(uint32_t index)
{
	return index < kGBufferCount ? kGBufferFormats[index] : Format::Unknown;
}

bool Renderer::CanUseDeferred(const Material& material) const
{
	// G-buffer 에 담지 못하는 것:
	//   블렌딩        한 픽셀에 표면이 여럿 겹쳐야 하는데 G-buffer 는 한 픽셀에 표면 하나
	//   unlit         조명을 안 받음 (알베도를 그대로 출력). 라이팅 패스를 거치면 안 됨
	//   투과          확산을 줄이고 알파를 바꾸는 값을 저장할 칸이 없음.
	//                 지금은 IsBlended 가 투과 재질을 이미 블렌딩으로 분류하므로
	//                 아래 검사는 방어용 (IsBlended 규칙이 바뀌어도 G-buffer 로 오지 않게)
	//   코팅 노멀 맵  세 번째 노멀을 저장할 칸이 없음 (코팅 노멀 = 기하 노멀로 가정하고 GB1 에 노멀 둘만 둠)
	//   머리카락      설정 hairDeferred 를 끄면 포워드의 머리카락 PS 로 그림
	//                 (docs/features/character-materials/character-materials-plan.html 4.8).
	//                 켜면 G-buffer 에 가닥 방향·기울임·투과를 담고 라이팅의 머리카락 변형이 셰이딩함 (stage5-plan 3.7)
	if (IsBlended(material) || material.unlit) return false;
	if (material.shadingModel == ShadingModel::Hair && !m_settings.hairDeferred) return false;
	if (material.transmissionFactor > 0.0f) return false;
	if (material.clearcoatFactor > 0.0f && !material.clearcoatNormalTexture.empty()) return false;
	return true;
}

bool Renderer::UseDeferred(const ViewTarget& view) const
{
	// 디버그 뷰 5 (UV) 는 G-buffer 에 UV 가 없어 그 프레임 전체를 포워드로 그림.
	return m_settings.deferred && view.HasGBuffer() && m_settings.debugView != 5;
}

bool Renderer::CreateGBuffer(ViewTarget& view, const std::string& base)
{
	for (uint32_t i = 0; i < kGBufferCount; ++i)
	{
		const std::string name = base + kGBufferNames[i];
		const TextureDesc desc{
			.width = view.width,
			.height = view.height,
			.format = kGBufferFormats[i],
			.mipLevels = 1,
			.bindFlags = TextureBind_RenderTarget | TextureBind_ShaderResource,
			.debugName = name.c_str(),
		};
		view.gbuffer[i] = m_device->CreateTexture(desc);
		if (!view.gbuffer[i].IsValid())
		{
			Log::Error("G-buffer 생성 실패 (%s, %ux%u). 이 뷰는 포워드로 그림.", name.c_str(), view.width, view.height);
			DestroyGBuffer(view);
			return false;
		}
	}

	// SSAO 타깃은 G-buffer 가 있을 때만 의미가 있음 (노멀을 GB1 에서 읽음).
	// 실패해도 디퍼드는 됨 — t29 에 흰색을 꽂음.
	CreateSsaoTargets(view, base);
	// 피부 SSS 타깃 (GB0·GB4·깊이를 읽음)은 이 뷰가 SSS 를 처음 돌릴 때 만듦
	// (UseSss → EnsureSssTargets, stage5-plan 3.1).
	view.sssName = base;
	view.sssFailed = false;
	const TextureHandle ao = view.ssaoBlur.IsValid() ? view.ssaoBlur : m_textures.GetWhite();

	// 라이팅 PS 의 G-buffer 셋. 순서 = CreateLayouts 의 gbufferLayout: t23 깊이, t25~t28, t29 SSAO, t32 GB4.
	const std::string setName = "Set_GBuffer_" + base;
	view.gbufferSet = m_device->CreateResourceSet(ResourceSetDesc{
		.layout = m_layouts[Layout_GBuffer],
		.bindings = { { .texture = view.depth }, { .texture = view.gbuffer[0] }, { .texture = view.gbuffer[1] }, { .texture = view.gbuffer[2] }, { .texture = view.gbuffer[3] }, { .texture = ao }, { .texture = view.gbuffer[4] } },
		.debugName = setName.c_str(),
	});
	if (!view.gbufferSet.IsValid())
	{
		Log::Error("G-buffer 셋 생성 실패 (%s). 이 뷰는 포워드로 그림.", setName.c_str());
		DestroyGBuffer(view);
		return false;
	}

	// 디퍼드 데칼의 장면 셋 (docs/features/decal/decal-plan.html 4.4).
	// 순서 = CreateLayouts 의 decalSceneLayout: t23 깊이, t26 GB1, t32 GB4,
	// t33 흰색 (색 드로우는 이 슬롯을 읽지 않음 — 노멀·거칠기 드로우는 복사본 셋을 씀).
	// 이 장면 셋을 못 만들면 이 뷰는 데칼 없이 그림 (RenderDecals 가 건너뜀).
	view.decalCopyFailed = false;
	const std::string decalSetName = "Set_DecalScene_" + base;
	view.decalSceneSet = m_device->CreateResourceSet(ResourceSetDesc{
		.layout = m_layouts[Layout_DecalScene],
		.bindings = { { .texture = view.depth }, { .texture = view.gbuffer[1] }, { .texture = view.gbuffer[4] }, { .texture = m_textures.GetWhite() } },
		.debugName = decalSetName.c_str(),
	});
	if (!view.decalSceneSet.IsValid())
	{
		Log::Warn("데칼 장면 셋 생성 실패 (%s). 이 뷰는 데칼 없이 그림.", decalSetName.c_str());
	}
	return true;
}

void Renderer::DestroyGBuffer(ViewTarget& view)
{
	if (m_device == nullptr) return;
	DestroySsaoTargets(view);
	DestroySssTargets(view);
	if (view.gbufferSet.IsValid())
	{
		m_device->DestroyResourceSet(view.gbufferSet);
	}
	view.gbufferSet = ResourceSetHandle{};
	if (view.decalSceneSet.IsValid())
	{
		m_device->DestroyResourceSet(view.decalSceneSet);
	}
	view.decalSceneSet = ResourceSetHandle{};
	DestroyDecalCopyTargets(view);
	for (TextureHandle& texture : view.gbuffer)
	{
		if (texture.IsValid())
		{
			m_device->DestroyTexture(texture);
		}
		texture = TextureHandle{};
	}
}

void Renderer::RenderDeferredScene(RHI::CommandList& cmd, const Scene& scene, ViewTarget& view, const Camera& camera, const char* debugName, uint32_t viewIndex)
{
	const std::string base = debugName ? debugName : "View";

	// ---- 1. G-buffer 패스: MRT 7장 (hdr·GB0~GB3·속도·GB4) + 깊이. 전부 지우고 시작 ----
	// 발광 타깃(view.hdr)은 클리어 색으로 지움 — 라이팅이 깊이 1 픽셀을 버리므로 하늘이 없는 씬은 이 색이 배경으로 남음.
	// G-buffer 의 클리어 값은 의미가 없음 (배경 픽셀은 라이팅이 읽지 않음).
	cmd.Barrier(view.hdr, ResourceState::RenderTarget);
	cmd.Barrier(view.velocity, ResourceState::RenderTarget);
	cmd.Barrier(view.depth, ResourceState::DepthWrite);
	for (const TextureHandle& texture : view.gbuffer)
	{
		cmd.Barrier(texture, ResourceState::RenderTarget);
	}
	{
		const std::string name = base + "GBuffer";
		RenderPassDesc pass{
			.colors = {
				{ .texture = view.hdr, .load = LoadOp::Clear, .srgbView = false, .clearColor = { scene.clearColor[0], scene.clearColor[1], scene.clearColor[2], scene.clearColor[3] } },
				// sRGB 포맷(GB0·GB2)은 텍스처 자체가 _SRGB 라 srgbView 를 켜지 않아도 쓸 때 인코딩함.
				// GB3 는 UNORM(TYPELESS 리소스)이라 srgbView = false 로 UNORM RTV 를 고름 —
				// 켜면 금속성·F90 이 감마 인코딩된 채 저장됨.
				{ .texture = view.gbuffer[0], .load = LoadOp::Clear, .srgbView = false },
				{ .texture = view.gbuffer[1], .load = LoadOp::Clear, .srgbView = false },
				{ .texture = view.gbuffer[2], .load = LoadOp::Clear, .srgbView = false },
				{ .texture = view.gbuffer[3], .load = LoadOp::Clear, .srgbView = false },
				// 속도 (0 = 움직임 없음). 포워드 패스가 Load 로 이어 씀 (포워드 불투명·하늘)
				{ .texture = view.velocity, .load = LoadOp::Clear, .srgbView = false, .clearColor = { 0.0f, 0.0f, 0.0f, 0.0f } },
				// GB4 셰이딩 모델 (0 = 일반). 배경 픽셀은 라이팅이 읽지 않음
				{ .texture = view.gbuffer[4], .load = LoadOp::Clear, .srgbView = false, .clearColor = { 0.0f, 0.0f, 0.0f, 0.0f } },
			},
			.colorCount = 7,
			.depth = { .texture = view.depth, .load = LoadOp::Clear },
			.debugName = name.c_str(),
		};
		GpuProfileScope gpuScope(cmd, "GBuffer");
		PipelineStatsScope statsScope(cmd, Profiler::PipelineStats_GBuffer, viewIndex == 0);
		cmd.BeginRenderPass(pass);
		cmd.SetStencilRef(kStencilNoDecal);   // 스키닝 PSO 의 Replace 가 쓰는 값 (데칼 제외 비트, 4단계). BeginRenderPass 가 0 으로 되돌리므로 그 뒤에 정함
		DrawItems(cmd, scene, camera, ObjectCullCamera(camera, viewIndex), DrawMode::GBuffer, viewIndex == 0 && m_gpuCullThisFrame, viewIndex == 0 && m_occlusionThisFrame);
		cmd.EndRenderPass();
		if (viewIndex == 0 && m_occlusionThisFrame)
		{
			// 가림 컬링 뒤 패스: 방금 그린 깊이로 다시 검사해, 앞에서 미뤘지만 실제로 보이는 것을 같은 타깃에 이어 그림
			{
				GpuProfileScope lateScope(cmd, "OcclusionLate");
				DispatchOcclusionLate(cmd);
			}
			const std::string lateName = base + "GBufferLate";
			for (uint32_t i = 0; i < pass.colorCount; ++i)
			{
				pass.colors[i].load = LoadOp::Load;
			}
			pass.depth.load = LoadOp::Load;
			pass.debugName = lateName.c_str();
			GpuProfileScope lateScope(cmd, "GBufferLate");
			cmd.BeginRenderPass(pass);
			DrawOcclusionBatches(cmd, 1);
			cmd.EndRenderPass();
		}
	}

	// ---- 1a. 디퍼드 데칼 (docs/features/decal/decal-plan.html 4.3, RendererDecal.cpp) ----
	// GB0·GB2·GB3 가 아직 렌더 타깃일 때 상자를 그려 섞음.
	// 이 뷰에 보이는 데칼이 없으면 아무것도 하지 않음 (배리어도 없음).
	// 그렸으면 GB1·GB4 는 ShaderResource, 깊이는 DepthRead 로 나옴 —
	// 아래 2단계 (읽기 상태로 바꾸는 배리어) 가 이어받음.
	RenderDecals(cmd, view, camera, viewIndex == 0, &view != &m_probeView);

	// ---- 2. 읽기 상태로: G-buffer → SRV, 깊이 → DepthRead (DepthRead 는 픽셀 셰이더 SRV 읽기도 포함) ----
	for (const TextureHandle& texture : view.gbuffer)
	{
		cmd.Barrier(texture, ResourceState::ShaderResource);
	}
	cmd.Barrier(view.depth, ResourceState::DepthRead);

	// ---- 3. SSAO (5단계). 꺼져 있어도 G-buffer 셋이 t29 에 ssaoBlur 를 꽂고 있으므로 SRV 상태는 맞춰 둠 ----
	const bool ssao = m_ssaoSettings.enabled && view.HasSsao() && !view.probeCapture;   // 반사 프로브 캡처 뷰는 SSAO·SSS·SSR 없음 (reflection-probe-plan 4.4)
	if (ssao)
	{
		GpuProfileScope gpuScope(cmd, "Ssao");
		RenderSsao(cmd, view);
	}
	else if (view.ssaoBlur.IsValid())
	{
		cmd.Barrier(view.ssaoBlur, ResourceState::ShaderResource);
	}

	// ---- 4. 디퍼드 라이팅: 풀스크린 삼각형, 깊이 없음, view.hdr 에 가산 ----
	// 피부 SSS (docs/features/character-materials/character-materials-plan.html 4.5):
	// 그리기 목록에 디퍼드 피부가 있으면 SSS 변형을 써서 피부 픽셀의 확산 조도를 sssDiffuse 에 따로 씀
	// (하늘 픽셀은 라이팅이 버리므로 0 으로 지우고 시작).
	// 없으면 보통 디퍼드 라이팅 PSO 를 그대로 씀.
	const bool sss = !view.probeCapture && UseSss(view);
	{
		const std::string name = base + "DeferredLight";
		if (sss)
		{
			cmd.Barrier(view.sssDiffuse, ResourceState::RenderTarget);
		}
		const RenderPassDesc pass = sss
			? RenderPassDesc{
				  .colors = { { .texture = view.hdr, .load = LoadOp::Load }, { .texture = view.sssDiffuse, .load = LoadOp::Clear, .clearColor = { 0.0f, 0.0f, 0.0f, 0.0f } } },
				  .colorCount = 2,
				  .debugName = name.c_str(),
			  }
			: RenderPassDesc{
				  .colors = { { .texture = view.hdr, .load = LoadOp::Load } },
				  .colorCount = 1,
				  .debugName = name.c_str(),
			  };
		GpuProfileScope gpuScope(cmd, "DeferredLight");
		cmd.BeginRenderPass(pass);
		// 디퍼드 머리카락이 있는 프레임은 머리카락 변형 (stage5-plan 3.7)
		const PipelineHandle pipeline = sss ? GetSssPipeline(m_drawListHasHair ? Pass_DeferredLightSssHair : Pass_DeferredLightSss) : GetDeferredLightPipeline(m_drawListHasHair);
		if (pipeline.IsValid())
		{
			cmd.SetPipelineState(pipeline);
			cmd.SetResourceSet(kSetFrame, m_frameSet);          // 조명·그림자·IBL·클러스터 (b0 = 이 뷰의 카메라)
			cmd.SetResourceSet(kSetGBuffer, view.gbufferSet);   // t23 깊이, t25~t28, t29 SSAO
			cmd.Draw(3, 0);                                     // 정점 버퍼 없음 — ScreenVS 가 SV_VertexID 로 삼각형을 만듦
			++m_stats.pipelineSwitches;
			++m_stats.draws;
			m_stats.triangles += 1;
		}
		cmd.EndRenderPass();
	}

	// ---- 4a·4b. 피부 SSS 블러: 가로 (sssDiffuse → sssTemp), 세로 (→ hdr 에 × 알베도 가산). 포워드 앞이라 머리카락·블렌딩은 섞이지 않음.
	// 디버그 뷰 20 은 블러 전 조도를 라이팅이 직접 그렸으므로 건너뜀. 깊이는 아직 DepthRead (블러가 읽음).
	if (sss && m_settings.debugView != 20 && m_settings.debugView != 21)
	{
		GpuProfileScope gpuScope(cmd, "Sss");
		RenderSss(cmd, view, camera, viewIndex == 0);
	}

	// ---- 4c. 화면 공간 반사 (docs/features/puddle-water/puddle-water-plan.html): 추적 (컴퓨트) → 합성 (hdr 가산). 포워드 앞이라 포워드 불투명·하늘·
	// 블렌딩은 비치지 않음 (하늘 자리는 큐브맵 반사 그대로). 깊이는 아직 DepthRead, 나갈 때 hdr 는 RenderTarget.
	if (!view.probeCapture && UseSsr(view))
	{
		GpuProfileScope gpuScope(cmd, "Ssr");
		RenderSsr(cmd, view, viewIndex == 0);
	}

	// ---- 5. 포워드: 깊이를 다시 쓰기 상태로 (포워드 불투명이 깊이를 씀). 하늘은 G-buffer 깊이로 가려짐 ----
	// 안개가 있는 프레임은 불투명·하늘 → 안개 → 블렌딩으로 나눔.
	// 안개는 깊이로 거리를 구하는데 블렌딩 항목은 깊이를 쓰지 않으므로, 블렌딩 뒤에 안개를 덮으면
	// 가까운 레이저도 먼 배경의 거리만큼 사라짐. 블렌딩 재질은 PS 에서 자기 거리만큼 안개를 받음 (Shaders/Fog.hlsli).
	const bool fog = UseFog(view) && GetFogPipeline().IsValid();
	cmd.Barrier(view.depth, ResourceState::DepthWrite);
	const auto drawForward = [&](const char* suffix, DrawMode mode)
	{
		const std::string name = base + suffix;
		const RenderPassDesc pass{
			.colors = { { .texture = view.hdr, .load = LoadOp::Load }, { .texture = view.velocity, .load = LoadOp::Load } },
			.colorCount = 2,
			.depth = { .texture = view.depth, .load = LoadOp::Load },
			.debugName = name.c_str(),
		};
		GpuProfileScope gpuScope(cmd, mode == DrawMode::Blended ? "ForwardBlended" : "Forward");
		PipelineStatsScope statsScope(cmd, Profiler::PipelineStats_Forward, viewIndex == 0 && mode != DrawMode::Blended);   // 쿼리는 프레임에 한 번
		cmd.BeginRenderPass(pass);
		DrawItems(cmd, scene, camera, ObjectCullCamera(camera, viewIndex), mode, viewIndex == 0 && m_gpuCullThisFrame);   // 셋 1 을 오브젝트 셋으로 되돌려 꽂음 (라이팅이 G-buffer 셋을 꽂았음)
		cmd.EndRenderPass();
	};
	drawForward("Forward", fog ? DrawMode::ForwardOpaque : DrawMode::ForwardRest);

	// ---- 6. 안개. 파티클·빗줄기·검 궤적 (RenderScenePass 의 두 번째 패스) 은 안개를 받지 않음 ----
	if (fog)
	{
		RenderFog(cmd, view, base);
		drawForward("Blended", DrawMode::Blended);
	}

	if (viewIndex == 0)
	{
		m_stats.deferredPath = true;
		m_stats.ssao = ssao;
		m_stats.sss = sss && m_settings.debugView != 20;
	}
}

bool Renderer::UseFog(const ViewTarget& view) const
{
	return m_fogSettings.enabled && m_fogSettings.density > 0.0f && m_settings.debugView == 0 && UseDeferred(view);   // 디버그 뷰는 진단 색이 흐려지지 않게 뺌
}

void Renderer::RenderFog(RHI::CommandList& cmd, ViewTarget& view, const std::string& base)
{
	// 깊이를 SRV 로 읽으므로 잠깐 DepthRead 로 바꿨다가 되돌림 (뒤의 블렌딩 패스와 RenderScenePass 가 DepthWrite 를 기대함)
	cmd.Barrier(view.depth, ResourceState::DepthRead);
	{
		const std::string name = base + "Fog";
		const RenderPassDesc pass{
			.colors = { { .texture = view.hdr, .load = LoadOp::Load } },
			.colorCount = 1,
			.debugName = name.c_str(),
		};
		GpuProfileScope gpuScope(cmd, "Fog");
		cmd.BeginRenderPass(pass);
		cmd.SetPipelineState(GetFogPipeline());
		cmd.SetResourceSet(kSetFrame, m_frameSet);          // b0 (안개 칸 · invViewProj)
		cmd.SetResourceSet(kSetGBuffer, view.gbufferSet);   // t23 깊이
		cmd.Draw(3, 0);
		++m_stats.pipelineSwitches;
		++m_stats.draws;
		m_stats.triangles += 1;
		cmd.EndRenderPass();
	}
	cmd.Barrier(view.depth, ResourceState::DepthWrite);
}

PipelineHandle Renderer::GetFogPipeline()
{
	if (m_fogPipeline.IsValid()) return m_fogPipeline;
	// FP16 view.hdr 에 합성 (BuildPassDescs 의 Pass_Fog 블렌드). 깊이 없음.
	PipelineStateDesc desc = m_passDesc[Pass_Fog];
	desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;
	desc.rtvCount = 1;
	m_fogPipeline = m_device->CreatePipeline(desc);
	return m_fogPipeline;
}

PipelineHandle Renderer::GetGBufferPipelineFor(const Material& material, VertexFormat vertexFormat, bool mirrored, bool ocean, bool instanced, bool lodFade)
{
	// 메인 PSO (GetPipelineFor) 와 같은 키에서 블렌딩·머리카락 비트(11·15)만 뺀 것 —
	// 블렌딩 재질은 G-buffer 로 오지 않음.
	// 비트 12 = 바다 VS.
	const bool wireframe = m_settings.wireframe || material.wireframe;
	const bool cullBack = m_settings.cullBack && !material.doubleSided;
	const bool skinned = vertexFormat == VertexFormat::PositionColorNormalTexcoordTangentSkin;
	const bool oceanVs = ocean && !skinned;
	const bool instancedVs = instanced && !skinned && !oceanVs;   // 인스턴스 변형 (3단계, 비트 13. 메인과 같음)
	const bool lodFadeVs = lodFade && instancedVs;                // 메시 LOD 크로스페이드 변형 (비트 14. 메인과 같음)
	const uint32_t key = static_cast<uint32_t>(vertexFormat) | (mirrored ? 1u << 8 : 0u) | (wireframe ? 1u << 9 : 0u) | (cullBack ? 1u << 10 : 0u) | (oceanVs ? 1u << 12 : 0u) | (instancedVs ? 1u << 13 : 0u) | (lodFadeVs ? 1u << 14 : 0u);
	auto found = m_gbufferPipelines.find(key);
	if (found != m_gbufferPipelines.end()) return found->second;

	PipelineStateDesc desc = m_passDesc[skinned ? Pass_GBufferSkin : (oceanVs ? Pass_GBufferOcean : (lodFadeVs ? Pass_GBufferLodFade : (instancedVs ? Pass_GBufferInstanced : Pass_GBuffer)))];
	desc.vertexLayout = instancedVs ? kVertexLayoutPCNTTInstanced : GetVertexLayout(vertexFormat);
	desc.rasterizer.frontCounterClockwise = mirrored ? !desc.rasterizer.frontCounterClockwise : desc.rasterizer.frontCounterClockwise;
	desc.rasterizer.fill = wireframe ? FillMode::Wireframe : FillMode::Solid;
	desc.rasterizer.cull = cullBack ? CullMode::Back : CullMode::None;
	// MRT 7장의 포맷을 모두 적음 (D3D12 PSO 는 렌더 타깃 포맷을 알아야 함. 기본값은 [0] 만 있음).
	desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;
	for (uint32_t i = 0; i < 4; ++i)
	{
		desc.rtvFormats[1 + i] = kGBufferFormats[i];
	}
	desc.rtvFormats[5] = kVelocityFormat;     // 속도 (GBufferPixelShader 의 SV_Target5)
	desc.rtvFormats[6] = kGBufferFormats[4];  // GB4 (SV_Target6)
	desc.rtvCount = 7;
	desc.dsvFormat = Format::D24_UNORM_S8_UINT;
	// 데칼 제외 스텐실 (docs/features/decal/decal-plan.html 4단계):
	// 모든 G-buffer PSO 가 비트 kStencilNoDecal 을 씀 —
	// 스키닝 메시 (캐릭터 옷·피부·머리카락) 는 1 (Replace, 참조값 = 그 비트), 나머지는 0 (Zero).
	// 나머지도 써야 하는 이유: 깊이 프리패스가 없고 그리는 순서도 정해져 있지 않아,
	// 캐릭터를 먼저 그린 뒤 그 앞의 기둥을 그리면 기둥 픽셀에 캐릭터의 비트가 남음.
	// 깊이 실패는 Keep (가려진 드로우가 비트를 바꾸지 않음).
	desc.depthStencil.stencilEnable = true;
	desc.depthStencil.stencilReadMask = kStencilNoDecal;
	desc.depthStencil.stencilWriteMask = kStencilNoDecal;
	StencilFaceDesc stencilFace;
	stencilFace.func = CompareFunc::Always;
	stencilFace.passOp = skinned ? StencilOp::Replace : StencilOp::Zero;
	stencilFace.depthFailOp = StencilOp::Keep;
	stencilFace.failOp = StencilOp::Keep;
	desc.depthStencil.front = stencilFace;
	desc.depthStencil.back = stencilFace;
	const PipelineHandle handle = m_device->CreatePipeline(desc);
	if (handle.IsValid())
	{
		m_gbufferPipelines.emplace(key, handle);
	}
	return handle;
}

PipelineHandle Renderer::GetDeferredLightPipeline(bool hair)
{
	PipelineHandle& cached = hair ? m_deferredLightHairPipeline : m_deferredLightPipeline;
	if (cached.IsValid()) return cached;
	// FP16 view.hdr 에 가산 (BuildPassDescs 의 Pass_DeferredLight 블렌드). 깊이 없음.
	PipelineStateDesc desc = m_passDesc[hair ? Pass_DeferredLightHair : Pass_DeferredLight];
	desc.rtvFormats[0] = Format::R16G16B16A16_FLOAT;
	desc.rtvCount = 1;
	cached = m_device->CreatePipeline(desc);
	return cached;
}
