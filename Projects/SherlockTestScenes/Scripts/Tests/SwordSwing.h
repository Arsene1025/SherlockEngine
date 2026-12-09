#pragma once
#include "Scene/Script.h"

// 실험용 스크립트 (Scripts\Tests\): 검 궤적 테스트 씬 SwordTrail.json 의 피벗을 빠르게 휘두름 (docs/features/sword-trail/sword-trail-plan.html).
// 휘두르기 애니메이션 클립이 없어서 스크립트로 대신함.
//
// 피벗의 로컬 +Y 가 칼날 방향. 로컬 Z 축(roll)으로 swingAngle 만큼 swingTime 동안 쓸고, holdTime 쉬고, 반대로 쓸고, 쉬기를 반복.
// 쓸어 가는 면은 tilt(pitch)·heading(yaw)으로 비스듬히 눕힘 (참고 화면처럼 사선 베기). 같은 오브젝트의 TrailRenderer 를
// 휘두르는 동안(+ trailTail 초)만 emitting — 스윙마다 새 띠가 생기고 쉬는 동안 남은 궤적이 사라짐.
// 재생(Play) 중에만 돎. 결정적 스크린샷은 --play=1 --frame-dt=<초> --particle-step=<같은 값> (스크립트 dt 와 궤적 dt 를 같이 고정).
class SwordSwing : public Script
{
public:
	const char* GetTypeName() const override;   // SHERLOCK_SCRIPT 가 정의함 (.cpp)
	void Reflect(PropertyVisitor& v) override;
	void Start() override;
	void Update(float dt) override;

	float swingAngle = 230.0f;   // 한 번에 쓰는 각도 (도)
	float swingTime = 0.22f;     // 쓰는 시간 (초)
	float holdTime = 0.5f;       // 쓴 뒤 쉬는 시간 (초)
	float tilt = 35.0f;          // 쓰는 면을 앞으로 눕히는 각도 (pitch, 도)
	float heading = 25.0f;       // 쓰는 면을 옆으로 돌리는 각도 (yaw, 도)
	float trailTail = 0.03f;     // 쓰기가 끝난 뒤에도 궤적을 기록하는 시간 (초)

private:
	float m_elapsed = 0.0f;
};
