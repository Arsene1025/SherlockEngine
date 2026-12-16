#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"
#include "Scene/JointPoint.h"
#include <cstdint>
#include <string>
#include <vector>
#include <DirectXMath.h>

// 웅덩이 파동을 흔드는 오브젝트 (docs/features/puddle-water/puddle-water-plan.html 3.6).
// 플레이어·몬스터 구분 없이 붙이면 됨.
// 렌더러 (RendererRainWaves.cpp PrepareRainWaves) 가 프레임마다 이 컴포넌트를 단 오브젝트를 훑어
// 발 위치를 구하고, 발이 바닥에 닿아 있으면 그 자리의 높이장을 가우스 모양으로 눌러 파동을 만듦.
// 웅덩이가 아닌 칸은 시뮬레이션이 높이 0 으로 묶어 벽으로 다루므로, 웅덩이 밖에 선 발 자리에는 파동이 보이지 않음.
//
// 발 고르는 순서 (CollectFeet, docs/features/water-contact-points/water-contact-points-plan.html 3.4):
//   1) useFeet 가 꺼져 있으면 이 오브젝트의 월드 위치 하나를 씀.
//   2) points 가 있으면 그 점들을 씀. 점마다 조인트를 이름으로 정확히 고름 (인스펙터 드롭다운).
//      조인트를 못 찾은 점은 건너뛰며 오브젝트 위치로 대신하지 않음 —
//      대신하면 발이 아닌 자리에서 늘 닿아 있는 발이 되고, 설정이 틀린 게 화면에 드러나지 않기 때문.
//   3) points 가 비면 이 오브젝트나 자손의 스킨 메시에서 조인트 이름에
//      footNames (쉼표로 나눔, 대소문자 무시, 부분 일치) 가 들어간 조인트를 고름.
//      맞는 조인트가 없거나 스킨이 아니면 이 오브젝트의 월드 위치 하나를 씀.
//
// 접촉: 발 월드 y − 이 오브젝트 월드 y 가 contactHeight 보다 크면 발을 든 것
//       (이 오브젝트의 원점이 발바닥 높이에 있다고 가정).
// 세기: 발 속력 (지난 프레임과의 위치 차 ÷ 시간) 이 1.5 m/s 일 때 최대. 발이 막 닿은 걸음에는 디딤으로 한 번 더 누름.
// 이 컴포넌트는 값만 들고 있음 (Update 없음).
class SHERLOCK_API WaterInteractor : public Behaviour
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;

	static constexpr uint32_t kMaxFeet = 64;   // 오브젝트마다 발 수 상한 (렌더러의 발 기억 키 = 오브젝트 ID × 64 + slot)

	struct Foot
	{
		DirectX::XMFLOAT3 position;   // 월드
		float radius;                 // 누르는 가우스 반지름 (m), [0.02, 1] 로 자름
		uint32_t slot;                // 발 기억 키의 순번. points 를 쓰면 목록 순번 (못 찾은 점이 있어도 뒤 점의 기억이 밀리지 않음)
	};
	// 이번 프레임의 발 (위 순서). owner = 이 컴포넌트를 단 오브젝트.
	// 렌더러 (파동) 와 에디터 (씬 뷰 점 표시) 가 같이 씀.
	void CollectFeet(const Scene& scene, const GameObject& owner, std::vector<Foot>& out) const;

	float radius = 0.12f;            // 누르는 가우스의 반지름 (m). [0.02, 1]
	float strength = 1.0f;           // 누르는 세기 배율. [0, 4]. 1 이면 걸음마다 최대 2 mm
	bool useFeet = true;             // 발 조인트를 찾음. 끄면 오브젝트 위치 하나
	std::string footNames = "toebase";   // points 가 빌 때만. 조인트 이름(소문자)에 들어 있으면 발로 봄 (쉼표로 나눔). Mixamo 는 발마다 ToeBase 하나 ("toe" 는 Toe_End 까지 걸려 발이 둘)
	float contactHeight = 0.08f;         // 발 y − 원점 y 가 이보다 크면 발을 든 것 (m). [0, 1]. 제자리 걷기의 ToeBase: 디딘 발 ≤ 0.05, 든 발 최고 0.12~0.22
	std::vector<JointPoint> points;      // 접촉점 (조인트 + 오프셋 + 반지름, 반지름 0 = radius). 있으면 footNames 대신 씀
};
