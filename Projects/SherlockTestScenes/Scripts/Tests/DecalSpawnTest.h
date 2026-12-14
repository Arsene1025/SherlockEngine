#pragma once
#include "Scene/Script.h"

// 실험용 스크립트 (SherlockTestScenes, Scripts\Tests\): 런타임 데칼 풀 검증 (docs/features/decal/decal-plan.html 6단계).
// 같은 오브젝트의 DecalPool 에 고정 목록의 총자국을 everyFrames 프레임마다 한 발씩 찍음 (난수 없음 — 같은 --frame-dt 면 같은 화면).
// 목록 (Decal.json 의 G 자리, WallG 앞면 z = 8.85): 벽 격자 12발 → 벽 군집 6발 → 바닥 줄 6발 = 24발.
class DecalSpawnTest : public Script
{
public:
	const char* GetTypeName() const override;   // SHERLOCK_SCRIPT 가 정의함 (.cpp)
	void Reflect(PropertyVisitor& v) override;
	void Start() override;
	void Update(float dt) override;

	int everyFrames = 2;
	int fillGrid = 0;     // > 0 이면 고정 목록 대신 첫 Update 에 바닥 (0,0,3) 둘레 fillGrid² 칸 격자 (간격 0.75 m) 를 한꺼번에 찍음 — 비용 측정용
	bool rotate = true;   // false = 모든 발 회전 0 (방향 확인용: 바닥은 텍스처 위쪽 = 월드 +Z, 벽은 월드 위쪽)

private:
	int m_frame = 0;
	int m_shot = 0;
};
