#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"
#include <DirectXMath.h>
#include <string>

// 비 (docs/features/rain/rain-plan.html). 어느 오브젝트에나 붙이면 카메라 주변에 빗줄기가 내리고, 비를 맞는 표면이 젖음.
// 오브젝트의 위치는 쓰지 않음 — 비는 늘 카메라를 따라감 (빗방울은 월드 격자에 고정되어 카메라가 움직여도 미끄러지지 않음).
//
// 빗줄기와 젖음은 위에서 내려다본 깊이 맵 (차폐 맵) 하나를 같이 써서,
// 지붕·처마·회랑 아래에는 비가 내리지 않고 바닥도 마름.
// 이 컴포넌트는 값만 들고 있음 (Update 를 쓰지 않아 편집 모드에서도 비가 내림). 게임 스크립트가 GetBehaviour<Rain>() 으로
// intensity 를 바꾸면 빗줄기는 바로, 젖음은 wetTime·dryTime 에 따라 천천히 따라감.
// 씬에 하나: 첫 번째 Rain 만 쓰고 둘째부터는 무시함 (로그 경고 한 번).
class SHERLOCK_API Rain : public Behaviour
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;

	float intensity = 1.0f;   // 비 세기 0..1. 그리는 빗방울 수 = maxDrops × intensity, 젖음 목표 = wetness × intensity
	int maxDrops = 20000;     // 세기 1 일 때 빗방울 수. [0, 100000] 으로 자름. 20000 보다 적으면 물결·튐도 그 비율만큼 줄어듦
	float areaRadius = 15.0f;   // 카메라 중심 상자의 가로 반폭 (m)
	float areaHeight = 12.0f;   // 상자 높이 (m). 카메라 아래 1/3, 위 2/3
	float fallSpeed = 9.0f;     // 낙하 속력 (m/s)
	DirectX::XMFLOAT3 wind = DirectX::XMFLOAT3(1.5f, 0.0f, 0.5f);   // 바람 (m/s, 월드 xz 만 씀). 빗줄기가 기우는 정도
	float streakLength = 0.4f;    // 빗줄기 길이 (m)
	float streakWidth = 0.004f;   // 빗줄기 폭 (m). 화면에서는 최소 1 픽셀로 키우고 키운 만큼 어둡게 함
	DirectX::XMFLOAT3 color = DirectX::XMFLOAT3(0.7f, 0.75f, 0.8f);   // 빗줄기 색 (선형)
	float brightness = 1.0f;      // 빗줄기 밝기 (HDR 가산, 환경광 세기를 곱함. 1 픽셀보다 가는 줄은 폭 비율만큼 더 어두움)
	float nearFade = 0.5f;        // 카메라에서 이 거리(m) 안의 빗줄기는 흐려짐 (화면을 덮는 큰 줄 방지)
	float wetness = 1.0f;         // 세기 1 일 때 젖음 목표 (0 이면 빗줄기만)
	float wetTime = 20.0f;        // 젖음이 목표 쪽으로 63% 가는 시간 (초)
	float dryTime = 60.0f;        // 마를 때의 같은 시간 (초)
	float occlusionSize = 80.0f;  // 차폐 맵 한 변 (m). 카메라 xz 중심
	int occlusionResolution = 1024;   // 차폐 맵 해상도 (512·1024·2048 중 가까운 것)
	int seed = 1;                 // 빗방울 해시 씨앗
	// ---- 3단계 ----
	bool splashes = true;   // 지붕·바닥에서 튀는 물방울. 물결과 같은 자리·순간에 튀므로 튐 수는 물결과 같이 maxDrops·세기를 따름
	bool ripples = true;    // 위를 보는 젖은 면의 동심원 물결. 링이 생기는 칸 수 = maxDrops / 20000 (최대 1) × 세기
	float puddles = 0.5f;   // 웅덩이 양 0..1 (0 = 없음). 젖음이 충분할 때부터 자람
	// ---- 튐 물방울 (splashes 가 켜졌을 때) ----
	float splashSize = 0.005f;      // 물방울 굵기 (m). [0.001, 0.05]. 화면에서는 최소 1 픽셀로 키우고 키운 만큼 어둡게 함
	int splashDrops = 6;            // 카메라 가까이 (splashNearRadius 안) 튐 하나의 물방울 수. [1, 16]
	int splashFarDrops = 2;         // 그 밖 튐 하나의 물방울 수. [1, splashDrops]
	float splashNearRadius = 5.0f;  // 물방울을 splashDrops 개까지 내는 반지름 (m). 더 내는 물방울은 이 안에서도 멀수록 하나씩 줄어듦
	float splashSpeed = 1.0f;       // 튀는 속도 배율. [0.25, 2.2]. 1 이면 위로 0.8~1.6 m/s (높이 3~13 cm). 높이·거리는 제곱으로 커짐
	float splashBrightness = 2.0f;  // 물방울 밝기 (빗줄기 color 에 곱함, 가산). 플립북 방식도 이 값을 씀
	// ---- 튐 방식 ----
	int splashMode = 0;             // 0 = 물방울 (위의 해석식 물방울), 1 = 플립북 (튐 하나당 그림 한 장, splashTexture), 2 = 둘 다
	std::string splashTexture = "RainSplash/RainSplashFlipbook.png";   // 플립북 아틀라스 (Assets/Textures 기준). 못 읽으면 물방울만
	float splashFlipbookSize = 0.12f;   // 플립북 빌보드 한 변 (m). [0.01, 1]. 튐 수명은 0.25 초 ÷ splashSpeed
	// ---- 물방울 무작위 ----
	int splashDropsMin = 16;        // 튐마다 물방울 수를 [splashDropsMin, 그 자리의 최대] 에서 무작위로. [1, splashDrops] 로 자름 (기본 16 = 무작위 없음)
	float splashScatter = 0.0f;     // 물방울 방향의 무작위 정도 0..1. 0 = 고르게 퍼짐 (황금각), 1 = 물방울마다 아무 방향 (한쪽으로 몰리기도)
	// ---- 물결 링 모양 (ripples 가 켜졌을 때) ----
	// 링은 빗방울 칸 (0.35 m) 안에서만 계산하므로 rippleRadius + rippleWidth / 2 는 0.26 m (칸의 3/4) 로 자름.
	// 그 합이 0.14 m 를 넘으면 이웃 칸까지 보므로 (칸 2×2) 물결 계산이 약 4 배 듦.
	float rippleWidth = 0.0916f;    // 링 (도넛) 의 굵기 (m). [0.01, 0.2]
	float rippleRadius = 0.0875f;   // 링이 퍼지는 최대 반지름 (m). [0.01, 0.26 − rippleWidth / 2]
	float rippleSpeed = 0.11375f;   // 링이 퍼지는 속력 (m/s). 다 퍼지는 시간 = rippleRadius / rippleSpeed 를 [0.05, 0.77] 초로 자름 (0.77 초 = 빗방울 주기)
	float rippleStrength = 1.0f;    // 링이 노멀을 기울이는 세기 배율. [0, 4]
	// ---- 웅덩이 파동 (docs/features/puddle-water/puddle-water-plan.html 3.4·3.5) ----
	// 카메라 xz 를 중심으로, 한 변이 waveSize 인 사각형을 waveResolution² 칸 높이장으로 덮고
	// 1/60 초 걸음으로 파동 방정식을 풂.
	// WaterInteractor (또는 시험용 발 --rain-wave-test) 가 웅덩이를 밟아 파동을 만들고,
	// 웅덩이가 아닌 칸은 벽이라 파동이 튕김. 흔드는 것이 없으면 돌지 않음.
	bool waves = true;
	float waveSize = 16.0f;         // 격자 한 변 (m). [8, 48]
	int waveResolution = 512;       // 격자 칸 수 (한 변). 256·512·1024 중 가까운 것
	float waveSpeed = 0.5f;         // 파동 속력 (m/s). [0.1, 상한] — 상한 = 0.9 × 0.707 × 칸 크기 × 60 (512 칸·16 m 면 1.19 m/s)
	float waveHalfLife = 1.0f;      // 진폭이 절반이 되는 시간 (초). [0.1, 5]
	float waveStrength = 1.0f;      // 파동 기울기가 웅덩이 노멀을 기울이는 배율. [0, 4]
	// ---- 지붕 밑 바닥 (차폐 맵 경계, 위를 보는 면만) ----
	float shelterSoftness = 1.0f;   // 지붕 가장자리에서 안쪽으로 젖음이 0 이 되는 거리 (m, 들이치는 비). [0, 4]. 0 = 딱 끊김 (텍셀 쌍선형만)
	float shelterDamp = 0.3f;       // 지붕 밑 바닥에 남기는 최소 비 맞음. [0, 1]. 0.5 를 넘으면 지붕 밑에도 웅덩이가 생길 수 있음
};
