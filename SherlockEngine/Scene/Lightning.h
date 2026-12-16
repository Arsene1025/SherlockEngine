#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"

// 낙뢰 (docs/features/lightning/lightning-plan.html).
// 소유 오브젝트의 위치가 낙하 지점이고, 하늘의 한 점에서 그 지점까지 번개가 내리꽂힘.
// 이 컴포넌트는 값만 들고 있고 시간·모양·그리기·조명 번쩍임은 렌더러가 함:
// Renderer::AdvanceLightning → CollectLightning → UpdateLightning → DrawLightning
// (Graphics/RendererLightning.cpp).
//
// 편집 모드에서도 돎 (Update 를 쓰지 않음).
// 발동: autoStrike 면 [intervalMin, intervalMax] 초마다 저절로 치고,
// 스크립트가 strikeSerial 을 1 올리면 다음 프레임에 침.
//
// 모양: 낙뢰가 시작될 때 seed 와 낙뢰 번호로 정해져 월드에 굳음 —
// 낙뢰 중에 오브젝트가 움직여도 번개는 제자리에 남음.
// 재뇌격(다시 번쩍임)은 같은 모양을 씀.
//
// 낙하 지점: targetSpread 가 0 보다 크면 낙뢰마다 오브젝트 위치 둘레 수평 원 안에서 고름
// (높이는 오브젝트 높이 그대로 — 평평한 땅 가정).
//
// 색은 HDR: color × intensity 가 1 을 넘으면 블룸에 걸림.
// TAA·모션 블러 뒤, 블룸 앞에 가산으로 그림.

// 값 묶음. 렌더러가 프레임마다 복사해 둠 (다음 프레임 앞에서 시간을 진행할 때 컴포넌트 포인터를 쓰지 않으려고 —
// 그 사이 오브젝트가 지워질 수 있음).
struct SHERLOCK_API LightningParams
{
	// ---- 모양 ----
	float height = 150.0f;          // 시작점 높이 (낙하 지점 기준, m)
	float startSpread = 40.0f;      // 시작점이 옆으로 밀리는 반경 (m)
	float targetSpread = 0.0f;      // 낙하 지점이 오브젝트 위치에서 수평으로 밀리는 반경 (m, 낙뢰마다 원 안 무작위). 0 = 늘 오브젝트 위치
	int generations = 7;            // 중점 변위 단계 수 (본줄기 선분 2^n 개, [1, 10])
	float jaggedness = 0.18f;       // 미는 양 ÷ 선분 길이
	float branchChance = 0.3f;      // 본줄기 앞쪽 세 단계의 가운데 점마다 가지를 칠 확률 (0..1)
	float branchLength = 0.35f;     // 가지 길이 ÷ 분기점에서 낙하 지점까지 직선 거리
	float branchBrightness = 0.35f; // 가지 시작 밝기 (끝으로 갈수록 0)
	// ---- 띠 ----
	float width = 0.8f;             // 번짐까지 포함한 띠 폭 (m). 가지는 0.6 배
	float coreWidth = 0.25f;        // 그중 흰 심의 비율 (0..1)
	float minPixelWidth = 1.5f;     // 최소 화면 폭 (픽셀). 넓힌 만큼 밝기를 나눔
	DirectX::XMFLOAT3 color = DirectX::XMFLOAT3(0.75f, 0.85f, 1.0f);   // 선형 RGB
	float intensity = 12.0f;        // 색 배율 (HDR)
	float softness = 0.5f;          // 불투명 표면과 만나는 곳을 흐리게 하는 거리 (m). 0 = 끔
	// ---- 언제 ----
	bool autoStrike = true;         // 저절로 침
	float intervalMin = 4.0f;       // 낙뢰 사이 간격 범위 (초, 낙뢰가 시작된 때부터)
	float intervalMax = 9.0f;
	float firstDelay = 1.0f;        // 컴포넌트가 처음 보인 뒤(또는 재생 시작·씬 불러오기 뒤) 첫 낙뢰까지 (초)
	int strikeSerial = 0;           // 스크립트가 1 올리면 다음 프레임에 침 (렌더러는 지난번 본 값과 비교만 함)
	int seed = 1;                   // 모양·간격·재뇌격 난수의 씨앗
	// ---- 밝기 곡선 (docs/features/lightning/lightning-plan.html 3.3) ----
	float leaderTime = 0.06f;       // 선도가 위에서부터 내려오는 시간 (초)
	float leaderBrightness = 0.1f;  // 선도 밝기 (첫 뇌격 = 1)
	int strokes = 3;                // 뇌격 수의 최대 (첫 뇌격 포함, 실제 수는 1~이 값 사이 난수)
	float strokeGap = 0.07f;        // 뇌격 사이 간격 (초, ± 40 % 난수)
	float strokeHold = 0.034f;      // 뇌격마다 정점을 유지하는 시간 (초) — 프레임 사이에 정점이 떨어져도 보이게
	float strokeDecay = 0.025f;     // 뇌격이 줄어드는 시간 상수 (초). 띠 세기가 HDR 이라 꼬리가 길면 흰 선이 오래 남음
	float afterglow = 0.25f;        // 마지막 뇌격 뒤 잔광이 0 이 되는 시간 (초)
	float afterglowLevel = 0.12f;   // 잔광 시작 밝기 ÷ 마지막 뇌격 정점 (0..1). 0 = 잔광 없음 (뇌격 꼬리만)
	// ---- 조명 번쩍임 (2단계) ----
	int lightCount = 2;             // 낙하 지점 근처 점광원 수 (0..4)
	float lightIntensity = 60.0f;  // 점광원 세기 × 곡선
	float lightRange = 80.0f;       // 점광원 범위 (m)
	float flashAmbient = 1.5f;      // IBL·앰비언트 배율 = 1 + flashAmbient × f
	float flashSky = 1.5f;          // 하늘 배율 = 1 + flashSky × f
	float flashRange = 600.0f;      // 카메라에서 이 거리면 전역 번쩍임이 0 (m)
};

class SHERLOCK_API Lightning : public Behaviour, public LightningParams
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;
};
