#include "pch.h"
#include "Graphics/Renderer.h"
#include "RHI/Device.h"
#include "RHI/CommandList.h"
#include "Graphics/ShaderConstants.h"
#include "Scene/Scene.h"
#include "Scene/Camera.h"
#include "Scene/GameObject.h"
#include "Scene/Rain.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>

// 비 (Renderer 의 멤버 함수를 파일만 나눠 구현함). 설계: docs/features/rain/rain-plan.html.
//
// 프레임 안에서 비가 지나는 길:
//   Prepare            PrepareRain: 첫 번째 Rain → 빗방울 수·젖음 보간·차폐 맵 위치 (텍셀 스냅)
//                      → b0 의 rain* 칸 (UploadPerFrameConstants)
//   BuildDrawList      그림자를 만드는 항목마다 차폐 맵 PSO
//                      (그림자 PSO 의 바이어스 없는 변형, DrawItem::occluderPipeline)
//   ShadowPass 다음    RenderRainOcclusionPass: 카메라 위에서 바로 아래로 직교 투영한 깊이
//                      → m_rainMap (프레임 셋 t24)
//   G-buffer / 포워드  재질 PS 의 ApplyWetness (MaterialSurface.hlsli) 가 t24 로 "비를 맞는 자리" 만 젖게 함
//   씬 패스 두 번째    DrawRain: 빗줄기 (Pass_Rain) 와 튐 (Pass_RainSplash).
//                      정점 버퍼 없이 SV_VertexID 로 위치를 계산 —
//                      상태 없는 절차적 파티클이라 시뮬레이션 패스가 없음
//                      (빗방울은 종단 속도로 떨어지므로 위치 = 시작 + 속도 × 시간)

using namespace DirectX;

namespace
{
	constexpr float kMapHeightAbove = 100.0f;   // 차폐 맵 윗면 = 카메라 y (1 m 로 내림) + 이 값. 이보다 높은 지붕은 차폐로 보지 않음
	constexpr float kMapDepthRange = 200.0f;    // 윗면에서 아래로 이 거리까지. 그 아래는 "열린 하늘" (깊이 1 = 아무것도 없음)
	constexpr float kSplashMaxUp = 1.6f;        // 속도 배율 1 일 때 물방울이 위로 튀는 최대 속력 (m/s). RainSplashVertexShader 와 같아야 함
	constexpr float kSplashGravity = 9.8f;      // RainSplashVertexShader 의 kSplashGravity
	constexpr float kImpactCycle = 1.0f / 1.3f; // 칸의 빗방울 주기 (초, Rain.hlsli 의 1 / kRainImpactRate). 튐 수명은 이보다 짧아야 함
	constexpr uint32_t kMaxSplashDrops = 16;    // 튐 하나의 물방울 수 상한 (그리는 쿼드 = 칸 수 × 물방울 수)
	constexpr float kImpactCell = 0.35f;        // 빗방울이 닿는 칸 크기 (m). Shaders/Rain.hlsli 의 kRainImpactCell 과 같아야 함
	constexpr float kRippleMaxReach = 0.75f;     // 물결 링 바깥 끝 (반지름 + 반폭) 의 상한 (칸). Rain.hlsli RainRipple 의 2×2 가 보는 거리
	constexpr float kRippleOwnCellReach = 0.4f;  // 바깥 끝이 이 값 (칸) 이하면 셰이더가 자기 칸만 봄 (rainSurface.w = 0)
	constexpr float kRippleSlope = 0.35f;        // rippleStrength 1 일 때 노멀 기울기 배율
	constexpr uint32_t kMaxSplashGrid = 256;   // 튐 격자 한 변의 최대 칸 수 (겹 둘 → 최대 13만 개)
	constexpr float kSoftDistance = 0.3f;       // 빗줄기가 장면 깊이와 만나는 곳을 흐리게 하는 거리 (m)
	constexpr float kReferenceDrops = 20000.0f; // maxDrops 기본값. 빗방울이 닿는 칸 비율(물결·튐)은 이 수에 대한 빗방울 비율(최대 1)을 곱함
	constexpr double kRainTimeWrap = 1000.0;    // b0 rainParams.w (물결 시간) 를 감는 주기 (초)
	constexpr float kFlipbookDuration = 0.25f;  // 플립북 튐 한 번의 길이 (초, splashSpeed 1 일 때). 아틀라스 16 프레임이 이 시간에 지나감. RainSplashVertexShader 와 같아야 함

	// 512·1024·2048 중 가장 가까운 것 (텍스처를 아무 크기로 만들지 않게).
	uint32_t SnapResolution(int value)
	{
		if (value <= 768) return 512;
		if (value <= 1536) return 1024;
		return 2048;
	}
}

void Renderer::PrepareRain(const Scene& scene, const Camera& camera, float totalTime)
{
	const float dt = std::clamp(totalTime - m_rainLastTime, 0.0f, 0.25f);   // 젖음 보간 (일시정지면 0, 긴 멈춤 뒤에는 자름)
	m_rainLastTime = totalTime;
	m_frameRain = FrameRain{};

	// 첫 번째 켜진 Rain (계층과 상관없음 — 위치를 쓰지 않으므로 씬의 평평한 목록을 그대로 훑음).
	const Rain* rain = nullptr;
	uint64_t rainObject = 0;
	for (const auto& objectPtr : scene.GetObjects())
	{
		for (const auto& behaviour : objectPtr->GetBehaviours())
		{
			const Rain* candidate = dynamic_cast<const Rain*>(behaviour.get());
			if (candidate == nullptr || !candidate->enabled) continue;
			if (rain == nullptr)
			{
				rain = candidate;
				rainObject = objectPtr->GetId();
			}
			else if (!m_rainExtraWarned)
			{
				m_rainExtraWarned = true;
				Log::Warn("Rain: 비가 둘 이상임. 첫 번째 것만 쓰고 '%s' 의 Rain 은 무시함.", objectPtr->GetName().c_str());
			}
		}
	}
	if (rain == nullptr)
	{
		m_rainPrevObject = 0;
		UpdateRainSet(m_textures.GetWhite());   // 플립북 텍스처를 붙잡고 있지 않게
		return;
	}

	FrameRain& frame = m_frameRain;
	frame.active = true;
	frame.objectId = rainObject;

	// ---- 시간과 젖음 ----
	// --rain-time 이면 시간 고정, 젖음은 바로 목표값 (스크린샷이 실행마다 같음). 씬 불러오기·재생 전환·Rain 이 새로 생긴 프레임도 바로
	// 목표값 — 천천히 젖고 마르는 것은 같은 Rain 의 세기를 바꿀 때만.
	const bool fixedTime = m_settings.rainTimeOverride >= 0.0f;
	const double time = fixedTime ? static_cast<double>(m_settings.rainTimeOverride) : static_cast<double>(totalTime);
	const float intensity = std::clamp(rain->intensity, 0.0f, 1.0f);
	const float wetTarget = std::clamp(rain->wetness, 0.0f, 1.0f) * intensity;
	if (m_rainSnapWetness || fixedTime || m_rainPrevObject != rainObject)
	{
		m_rainWetness = wetTarget;
	}
	else
	{
		// 지수 보간: tau 초 동안 남은 차이의 63% 를 따라감. 젖을 때와 마를 때 tau 가 다름.
		const float tau = wetTarget > m_rainWetness ? rain->wetTime : rain->dryTime;
		const float k = tau > 0.0f ? 1.0f - std::exp(-dt / tau) : 1.0f;
		m_rainWetness += (wetTarget - m_rainWetness) * k;
	}
	m_rainSnapWetness = false;
	m_rainPrevObject = rainObject;

	// ---- 차폐 맵: 카메라 xz 중심, 텍셀 크기로 스냅 (카메라가 움직여도 지붕 가장자리가 지글거리지 않게) ----
	const uint32_t resolution = SnapResolution(rain->occlusionResolution);
	const float size = (std::max)(rain->occlusionSize, 4.0f);
	const float texel = size / static_cast<float>(resolution);
	const XMFLOAT3 eye = camera.GetPosition();
	const float centerX = std::round(eye.x / texel) * texel;
	const float centerZ = std::round(eye.z / texel) * texel;
	const float top = std::floor(eye.y) + kMapHeightAbove;
	// 바로 아래를 보는 직교 카메라. LH 에서 up = +Z 면 뷰의 +x = 월드 +X, 뷰의 +y = 월드 +Z
	// → 맵 u = (x − minX) / size, v = 1 − (z − minZ) / size.
	// 깊이는 직교라 선형: 월드 y = top − depth × range.
	const XMMATRIX mapView = XMMatrixLookToLH(XMVectorSet(centerX, top, centerZ, 1.0f), XMVectorSet(0.0f, -1.0f, 0.0f, 0.0f), XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f));
	const XMMATRIX mapProj = XMMatrixOrthographicLH(size, size, 0.0f, kMapDepthRange);
	XMStoreFloat4x4(&frame.mapViewProj, mapView * mapProj);

	// 맵 텍스처 (해상도가 바뀌면 다시 만듦).
	// Render 가 프레임 셋을 꽂기 전에 ShaderResource 로 돌려 둠 (D3D11 은 SRV 를 꽂을 때 상태를 검사함).
	if (m_rainMapResolution != resolution || !m_rainMap.IsValid())
	{
		m_device->DestroyTexture(m_rainMap);
		m_frameSetRainMap = TextureHandle{};   // 핸들 값이 다시 쓰여도 프레임 셋을 새 뷰로 다시 만들게
		m_rainMap = m_device->CreateTexture(TextureDesc{
			.width = resolution,
			.height = resolution,
			.format = Format::D32_FLOAT,
			.mipLevels = 1,
			.bindFlags = TextureBind_DepthStencil | TextureBind_ShaderResource,
			.debugName = "RainOcclusionMap",
		});
		m_rainMapResolution = m_rainMap.IsValid() ? resolution : 0;
		if (!m_rainMap.IsValid())
		{
			Log::Error("Rain: 차폐 맵 생성 실패 (%u²). 지붕 아래도 비가 내림.", resolution);
		}
	}
	const bool hasMap = m_rainMap.IsValid();

	// ---- b0 칸 ----
	frame.rainParams = XMFLOAT4(intensity, m_rainWetness, hasMap ? 1.0f : 0.0f, static_cast<float>(std::fmod(time, kRainTimeWrap)));
	frame.rainMapXZ = XMFLOAT4(centerX - 0.5f * size, centerZ - 0.5f * size, 1.0f / size, texel);
	// 높이 비교 여유: 텍셀 두 개 + 5 cm.
	// 경사 지붕은 텍셀 안에서도 높이가 바뀌고, 젖음은 이 위치에서 맵을 읽은 그 면 자체가 "가장 위" 임.
	frame.rainMapY = XMFLOAT4(top, kMapDepthRange, 2.0f * texel + 0.05f, static_cast<float>(resolution));
	// 빗방울이 적으면 바닥을 때리는 빗방울도 적음:
	// 튐 수와 물결이 생기는 칸의 비율을 maxDrops / 기본값 (최대 1) 만큼 줄임.
	// 세기는 링 높이가 아니라 링 수로 반영 (빗방울 하나가 만드는 링의 크기는 같음).
	const float dropRatio = std::clamp(static_cast<float>(rain->maxDrops) / kReferenceDrops, 0.0f, 1.0f);
	// 물결 링 모양 (Rain::ripple*).
	// 픽셀은 겹마다 자기 칸 (또는 가까운 칸 2×2) 만 보므로, 링의 바깥 끝 (반지름 + 반폭) 을 칸의 3/4 로 자름 —
	// 떨어진 자리가 칸 가장자리에서 1/4 이상 안쪽이라 2×2 면 그 거리까지 빠짐없이 봄.
	// 바깥 끝이 칸의 0.4 이하면 자기 칸만 봄 (기본값 0.38 칸).
	// 이때 끝무렵 이미 흐려진 링이 칸 경계에서 조금 잘림.
	const float rippleHalfWidth = 0.5f * std::clamp(rain->rippleWidth, 0.01f, 0.2f);
	const float rippleRadius = std::clamp(rain->rippleRadius, 0.01f, kRippleMaxReach * kImpactCell - rippleHalfWidth);
	const float rippleDuration = std::clamp(rippleRadius / (std::max)(rain->rippleSpeed, 1.0e-4f), 0.05f, kImpactCycle);
	const bool rippleNeighbors = rippleRadius + rippleHalfWidth > kRippleOwnCellReach * kImpactCell;
	frame.rainSurface = XMFLOAT4(rain->ripples ? 1.0f : 0.0f, std::clamp(rain->puddles, 0.0f, 1.0f), dropRatio * intensity,
		rippleNeighbors ? 1.0f : 0.0f);
	frame.rainRipple = XMFLOAT4(XM_PI * kImpactCell / rippleHalfWidth, rippleRadius / kImpactCell, kImpactCycle / rippleDuration,
		kRippleSlope * std::clamp(rain->rippleStrength, 0.0f, 4.0f));
	// 지붕 밑 바닥 (Rain::shelter*):
	// 위를 보는 면은 격자 간격 s = 거리 / 2.5 의 5×5 점으로 상자 평균을 냄 (Rain.hlsli 의 RainExposure).
	// 평균 f 가 지붕 가장자리에서 0.5, 안쪽으로 2.5 s 에서 0 → 2f 를 쓰므로 그 거리에서 젖음이 0.
	const float shelterSoftness = std::clamp(rain->shelterSoftness, 0.0f, 4.0f);
	const float shelterStep = shelterSoftness / 2.5f;
	frame.rainShelter = XMFLOAT4(shelterStep, shelterStep > 0.0f ? 1.0f / shelterStep : 0.0f, std::clamp(rain->shelterDamp, 0.0f, 1.0f),
		shelterSoftness > 0.0f ? 1.2f / shelterSoftness : 0.0f);

	// ---- b8: 빗줄기·튐 ----
	RainConstants& c = frame.constants;
	const float radius = (std::max)(rain->areaRadius, 1.0f);
	const float height = (std::max)(rain->areaHeight, 1.0f);
	c.boxSize = XMFLOAT3(2.0f * radius, height, 2.0f * radius);
	c.boxBelow = 1.0f / 3.0f;
	c.velocity = XMFLOAT3(rain->wind.x, -(std::max)(rain->fallSpeed, 0.1f), rain->wind.z);
	// 시간 몫은 축마다 상자 크기로 감아 넘김:
	// 셰이더에서 velocity × t 를 곱하면 t 가 커질수록 float 정밀도가 떨어지고,
	// 시간 하나를 "높이 / 낙하 속력" 주기로 감으면 바람이 있는 xz 는 감는 순간 모든 빗방울이 옆으로 한꺼번에 뜀.
	c.fallOffset = XMFLOAT3(static_cast<float>(std::fmod(static_cast<double>(c.velocity.x) * time, static_cast<double>(c.boxSize.x))),
							static_cast<float>(std::fmod(static_cast<double>(c.velocity.y) * time, static_cast<double>(c.boxSize.y))),
							static_cast<float>(std::fmod(static_cast<double>(c.velocity.z) * time, static_cast<double>(c.boxSize.z))));
	c.dropCount = static_cast<uint32_t>(std::lround(std::clamp(rain->maxDrops, 0, 100000) * intensity));
	c.streakLength = (std::max)(rain->streakLength, 0.0f);
	c.streakWidth = (std::max)(rain->streakWidth, 0.0005f);
	const float brightness = (std::max)(rain->brightness, 0.0f);
	c.color = XMFLOAT3(rain->color.x * brightness, rain->color.y * brightness, rain->color.z * brightness);
	c.nearFade = (std::max)(rain->nearFade, 0.01f);
	c.softDistance = kSoftDistance;
	c.seed = static_cast<uint32_t>(rain->seed);
	// 튐은 물결과 같은 칸 (Rain.hlsli 의 RainImpactInCell) 에서 터짐.
	// 카메라 주변 splashRadius 를 덮는 정사각 격자 두 겹의 칸마다 물방울을 splashFarDrops 개 그림.
	// 그 안의 splashNearRadius 를 덮는 작은 격자 두 겹의 칸에는 이것을 포함해 splashDrops 개까지 더 그림
	// (splashRadius 를 뺀 세 값은 Rain 의 값).
	// 이번 주기에 빗방울이 떨어지지 않은 칸은 VS 가 버림.
	// 그래서 그리는 쿼드 수는 칸 수 × 물방울 수이고,
	// 실제로 보이는 튐 ≈ 원 안 칸 × rainSurface.z × (비행 시간 × 1.3).
	c.splashRadius = radius * 0.8f;
	c.splashGrid = (std::min)(static_cast<uint32_t>(std::ceil(2.0f * c.splashRadius / kImpactCell)) + 2u, kMaxSplashGrid);
	c.splashNearDrops = static_cast<uint32_t>(std::clamp(rain->splashDrops, 1, static_cast<int>(kMaxSplashDrops)));
	c.splashFarDrops = static_cast<uint32_t>(std::clamp(rain->splashFarDrops, 1, static_cast<int>(c.splashNearDrops)));
	c.splashNearRadius = std::clamp(rain->splashNearRadius, 0.0f, c.splashRadius);
	// 더 내는 물방울이 없으면 가까운 격자도 없음 (쿼드 번호 뒤쪽 구간이 0)
	const bool nearExtra = c.splashNearDrops > c.splashFarDrops && c.splashNearRadius > 0.0f;
	c.splashNearGrid = nearExtra ? (std::min)(static_cast<uint32_t>(std::ceil(2.0f * c.splashNearRadius / kImpactCell)) + 2u, c.splashGrid) : 0u;
	const bool splashes = rain->splashes && hasMap && frame.rainSurface.z > 0.0f;

	// 튐 방식 (Rain::splashMode): 0 = 물방울, 1 = 플립북, 2 = 둘 다.
	// 플립북은 튐 하나 = 빌보드 하나로, 쿼드 번호의 물방울 구간 뒤에 칸 수만큼 붙음
	// (플립북만이면 물방울 구간 없음). 아틀라스를 못 읽으면 (Load2D 가 흰색을 돌려줌 — 흰 사각형이 되지 않게)
	// 물방울 방식으로 그리고 이름마다 경고 한 번.
	TextureHandle splashTexture = m_textures.GetWhite();
	bool flipbook = false;
	const bool wantsFlipbook = rain->splashMode == 1 || rain->splashMode == 2;
	if (wantsFlipbook)
	{
		const TextureHandle loaded = rain->splashTexture.empty() ? TextureHandle{} : m_textures.Load2D(rain->splashTexture, false, &scene);
		uint32_t width = 0;
		uint32_t height = 0;
		if (loaded.IsValid() && m_textures.GetSize2D(rain->splashTexture, false, width, height))
		{
			splashTexture = loaded;
			flipbook = true;
		}
		else if (m_rainFlipbookWarned != rain->splashTexture)
		{
			m_rainFlipbookWarned = rain->splashTexture;
			Log::Warn("Rain: 튐 플립북 '%s' 를 읽지 못함. 물방울 방식으로 그림.", rain->splashTexture.c_str());
		}
	}
	UpdateRainSet(splashTexture);
	const uint32_t splashMode = flipbook ? (rain->splashMode == 2 ? 2u : 1u) : 0u;
	const uint32_t dropletQuads = splashMode == 1u ? 0u : 2u * (c.splashGrid * c.splashGrid * c.splashFarDrops + c.splashNearGrid * c.splashNearGrid * (c.splashNearDrops - c.splashFarDrops));
	const uint32_t flipbookQuads = flipbook ? 2u * c.splashGrid * c.splashGrid : 0u;
	c.splashCount = splashes ? dropletQuads + flipbookQuads : 0u;   // 쿼드 번호 = [물방울 구간][플립북 구간]
	// 속도 배율의 상한 2.2:
	// 가장 높이 튄 물방울의 비행 시간 2 × 1.6 × 2.2 / 9.8 ≈ 0.72 초가 칸의 빗방울 주기 0.77 초 안에 들게
	c.splashSpeed = std::clamp(rain->splashSpeed, 0.25f, 2.2f);
	// 튐 하나의 수명 (초): 물방울은 가장 높이 튄 물방울의 비행 시간,
	// 플립북은 kFlipbookDuration ÷ 속도 배율, 둘 다면 긴 쪽.
	// 플립북 프레임은 VS 가 같은 식으로 따로 구함 (이 값은 칸을 버리는 데만 씀)
	const float dropletPeriod = 2.0f * kSplashMaxUp * c.splashSpeed / kSplashGravity + 0.02f;
	const float flipbookPeriod = kFlipbookDuration / c.splashSpeed;
	const float period = splashMode == 0u ? dropletPeriod : (splashMode == 1u ? flipbookPeriod : (std::max)(dropletPeriod, flipbookPeriod));
	c.splashPeriod = (std::min)(period, kImpactCycle - 0.01f);
	c.splashSize = std::clamp(rain->splashSize, 0.001f, 0.05f);
	c.splashBrightness = (std::max)(rain->splashBrightness, 0.0f);
	c.splashMode = splashMode;
	c.splashFlipbookSize = std::clamp(rain->splashFlipbookSize, 0.01f, 1.0f);
	c.splashDropsMin = static_cast<uint32_t>(std::clamp(rain->splashDropsMin, 1, static_cast<int>(c.splashNearDrops)));
	c.splashScatter = std::clamp(rain->splashScatter, 0.0f, 1.0f);
	frame.drawRain = c.dropCount > 0 || c.splashCount > 0;

	m_stats.rainActive = true;
	m_stats.rainDrops = c.dropCount;
	m_stats.rainSplashes = c.splashCount;
	m_stats.rainWetness = m_rainWetness;
}

void Renderer::UploadRainConstants()
{
	// 비 셋은 빗줄기·튐 패스만 묶으므로 그릴 때만 올림
	// (D3D12 Dynamic 상수버퍼 규칙은 "묶기 전에 그 프레임에 한 번 씀").
	if (!m_frameRain.active || !m_frameRain.drawRain) return;
	m_device->UpdateBuffer(m_rainCB, &m_frameRain.constants, sizeof(RainConstants));
}

void Renderer::RenderRainOcclusionPass(RHI::CommandList& cmd)
{
	if (!m_rainMap.IsValid()) return;
	// 프레임 셋은 이 패스 전에 이미 꽂혀 있음 (t24 = 이 맵).
	// D3D11 은 BeginRenderPass 가 깊이 타깃의 SRV 바인딩을 풀고, 다음 씬 패스의 DrawItems 가 셋을 다시 꽂음.
	// D3D12 는 테이블이 DepthWrite 상태의 맵을 가리키지만 그림자 VS·알파 PS 는 t24 를 읽지 않음.
	cmd.Barrier(m_rainMap, ResourceState::DepthWrite);
	const RenderPassDesc pass{
		.colorCount = 0,
		.depth = { .texture = m_rainMap, .load = LoadOp::Clear, .clearDepth = 1.0f },   // 1 = 아무것도 없음 (열린 하늘)
		.debugName = "RainOcclusionPass",
	};
	cmd.BeginRenderPass(pass);
	const float resolution = static_cast<float>(m_rainMapResolution);
	cmd.SetViewport(Viewport{ .x = 0.0f, .y = 0.0f, .width = resolution, .height = resolution });
	DepthDrawState state;
	DrawDepthView(cmd, m_frameRain.mapViewProj, XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f), false, true, state, m_stats.rainOcclusionDraws, m_stats.rainOcclusionCulled);
	cmd.EndRenderPass();
	cmd.Barrier(m_rainMap, ResourceState::ShaderResource);   // 프레임 셋 t24 (빗줄기 VS, 재질 PS)
}

void Renderer::DrawRain(RHI::CommandList& cmd, const ViewTarget& view)
{
	const RainConstants& c = m_frameRain.constants;
	if (!view.particleDepthSet.IsValid()) return;
	// 셋: 0 = 프레임 (b0 = 이 뷰의 카메라, t24 차폐 맵), 1 = 비 (b8), 2 = 이 뷰의 깊이 (t23, 소프트 페이드).
	// 셋 번호가 파티클 패스와 같음.
	cmd.SetResourceSet(kSetFrame, m_frameSet);
	cmd.SetResourceSet(kSetParticle, m_rainSet);
	cmd.SetResourceSet(kSetParticleDepth, view.particleDepthSet);
	m_stats.resourceSetSwitches += 3;
	if (c.dropCount > 0)
	{
		const PipelineHandle pipeline = GetRainPipeline(false);
		if (pipeline.IsValid())
		{
			cmd.SetPipelineState(pipeline);
			++m_stats.pipelineSwitches;
			cmd.Draw(c.dropCount * 6u, 0);   // 빗방울 하나 = 쿼드 하나 = 정점 6 개. 정점 버퍼 없음
			++m_stats.draws;
		}
	}
	if (c.splashCount > 0)
	{
		const PipelineHandle pipeline = GetRainPipeline(true);
		if (pipeline.IsValid())
		{
			cmd.SetPipelineState(pipeline);
			++m_stats.pipelineSwitches;
			cmd.Draw(c.splashCount * 6u, 0);   // 물방울 하나 = 쿼드 하나
			++m_stats.draws;
		}
	}
}

PipelineHandle Renderer::GetRainPipeline(bool splash)
{
	PipelineHandle& cached = splash ? m_rainSplashPipeline : m_rainPipeline;
	if (cached.IsValid()) return cached;
	cached = m_device->CreatePipeline(m_passDesc[splash ? Pass_RainSplash : Pass_Rain]);   // 타깃 포맷까지 BuildPassDescs 가 채움
	return cached;
}

ResourceSetHandle Renderer::CreateRainSet(TextureHandle splashTexture)
{
	return m_device->CreateResourceSet(ResourceSetDesc{
		.layout = m_layouts[Layout_Rain],
		.bindings = { { .buffer = m_rainCB }, { .texture = splashTexture }, { .sampler = GetSampler(SamplerPreset::LinearClamp) } },   // b8, t0, s0
		.debugName = "Set_Rain",
	});
}

void Renderer::UpdateRainSet(TextureHandle splashTexture)
{
	// 세대가 바뀌면 (텍스처 캐시 비움·핫리로드) 같은 핸들 값이라도 다시 만듦 —
	// 지운 텍스처를 가리키는 셋을 묶지 않게.
	if (splashTexture == m_rainSetTexture && m_rainSetGeneration == m_textures.GetGeneration() && m_rainSet.IsValid()) return;
	const ResourceSetHandle created = CreateRainSet(splashTexture);
	if (!created.IsValid())
	{
		Log::Error("Rain: 비 셋을 다시 만들지 못함. 이전 셋을 그대로 씀.");
		return;
	}
	m_device->DestroyResourceSet(m_rainSet);
	m_rainSet = created;
	m_rainSetTexture = splashTexture;
	m_rainSetGeneration = m_textures.GetGeneration();
}

void Renderer::DestroyRainResources()
{
	if (m_device == nullptr) return;
	m_device->DestroyTexture(m_rainMap);
	m_rainMap = TextureHandle{};
	m_rainMapResolution = 0;
	m_device->DestroyResourceSet(m_rainSet);
	m_rainSet = ResourceSetHandle{};
	m_rainSetTexture = TextureHandle{};
}
