#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"
#include <string>

// 웅덩이 파동을 흔드는 오브젝트 (docs/features/puddle-water/puddle-water-plan.html 3.6). 플레이어·몬스터 구분 없이 붙이면 됨.
// 렌더러 (RendererRainWaves.cpp PrepareRainWaves) 가 프레임마다 이 컴포넌트를 단 오브젝트를 훑어 발 위치를 구하고, 발이 바닥에 닿아 있으면
// 그 자리의 높이장을 가우스 모양으로 눌러 파동을 만듦. 웅덩이 밖의 발은 시뮬레이션이 벽으로 묶어 보이지 않음.
//
// 발 찾기: 이 오브젝트나 자손의 스킨 메시에서 조인트 이름에 footNames (쉼표로 나눔, 대소문자 무시, 부분 일치) 가 들어간 조인트를 발로 씀.
// 맞는 조인트가 없거나 스킨이 아니거나 useFeet 가 꺼져 있으면 이 오브젝트의 월드 위치 하나를 씀.
// 접촉: 발 월드 y − 이 오브젝트 월드 y 가 contactHeight 보다 크면 발을 든 것 (이 오브젝트의 원점이 발바닥 높이에 있다고 가정).
// 세기: 발 속력 (지난 프레임과의 위치 차 ÷ 시간) 이 1.5 m/s 일 때 최대. 발이 막 닿은 걸음에는 디딤으로 한 번 더 누름.
// 이 컴포넌트는 값만 들고 있음 (Update 없음).
class SHERLOCK_API WaterInteractor : public Behaviour
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;

	float radius = 0.12f;            // 누르는 가우스의 반지름 (m). [0.02, 1]
	float strength = 1.0f;           // 누르는 세기 배율. [0, 4]. 1 이면 걸음마다 최대 2 mm
	bool useFeet = true;             // 발 조인트를 찾음. 끄면 오브젝트 위치 하나
	std::string footNames = "toebase";   // 조인트 이름(소문자)에 들어 있으면 발로 봄 (쉼표로 나눔). Mixamo 는 발마다 ToeBase 하나 ("toe" 는 Toe_End 까지 걸려 발이 둘)
	float contactHeight = 0.08f;         // 발 y − 원점 y 가 이보다 크면 발을 든 것 (m). [0, 1]. 제자리 걷기의 ToeBase: 디딘 발 ≤ 0.05, 든 발 최고 0.12~0.22
};
