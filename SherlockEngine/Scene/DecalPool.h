#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Decal.h"
#include <cstdint>
#include <vector>

// 런타임 데칼 풀 (docs/features/decal/decal-plan.html 6단계).
// 총자국처럼 재생 중에 자주 생기는 데칼.
//
// 오브젝트 하나 = 자국 종류 하나.
// 모양 (텍스처·크기·재질·페이드) 은 DecalLook 필드로 에디터에서 정하고, 스크립트가 Spawn 으로 자국을 찍음.
// 자국은 GameObject 가 아니라 이 컴포넌트 안의 칸 (링 버퍼) 이라 그리기 목록 캐시를 건드리지 않음.
//
//   capacity  칸 수 (1~256). 가득 차면 가장 오래된 칸을 덮어씀.
//             렌더러는 풀을 처음 본 프레임에 칸마다 상수 버퍼 하나와 바인딩 셋 하나씩 만듦.
//   lifetime  수명(초). 0 = 덮어쓸 때까지 남음.
//             경과 시간은 재생 중 Update(dt) 로 늘어서 일시정지하면 멈춤.
//   fadeTime  수명 끝의 몇 초 동안 불투명도를 1 → 0 으로 줄임 (color.a 에 곱함).
//
// 이 오브젝트의 위치·회전은 쓰지 않음 (자국은 월드 좌표). 꺼진 풀은 그리지 않지만 Spawn 은 받음.
// 스크립트 예:
//   if (DecalPool* pool = Find("BulletHoles")->GetBehaviour<DecalPool>())
//       pool->Spawn(hitPoint, hitNormal, angle);
class SHERLOCK_API DecalPool : public Behaviour, public DecalLook
{
public:
	DecalPool();
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;
	void Update(float dt) override;

	// 자국 하나를 찍음.
	//   position  맞은 점 (상자 중심)
	//   normal    맞은 면의 바깥 노멀 (상자 +Y, 투영은 −Y)
	//   rotation  노멀 둘레 회전 (라디안)
	//   scale     size 배율
	// 노멀이 0 이면 false 를 돌려줌.
	// 상자 X 축 = normal × 기준 축 (노멀이 거의 수직이면 월드 Z, 아니면 월드 Y) —
	// 바닥에 회전 0 이면 배치 데칼과 같은 방향 (X = 월드 X) 이고, 벽이면 텍스처 위쪽이 월드 위쪽임.
	bool Spawn(const DirectX::XMFLOAT3& position, const DirectX::XMFLOAT3& normal, float rotation = 0.0f, float scale = 1.0f);
	void Clear();   // 모든 칸을 비움

	int capacity = 64;
	float lifetime = 0.0f;
	float fadeTime = 1.0f;

	// ---- 렌더러·에디터가 읽음 ----
	struct Slot
	{
		Decal::Box box;
		float age = 0.0f;
		uint64_t serial = 0;   // 생긴 순번 (1 부터, 모든 풀이 함께 셈). 뷰 상한을 넘으면 작은 것 (풀과 상관없이 가장 오래된 자국) 부터 뺌
	};
	uint32_t GetCapacity() const;                       // capacity 를 [1, 256] 로 자른 값 (렌더러가 미리 만드는 칸 수)
	uint32_t GetAliveCount() const { return m_count; }
	// 오래된 것부터 i 번째 (0 ≤ i < GetAliveCount()) 의 칸 번호 (0 ≤ 번호 < GetCapacity()).
	// 렌더러는 이 번호로 GPU 자원을 찾음
	uint32_t GetAliveSlotIndex(uint32_t i) const { return (m_oldest + i) % static_cast<uint32_t>(m_slots.size()); }
	const Slot& GetSlot(uint32_t slotIndex) const { return m_slots[slotIndex]; }
	float GetFade(const Slot& slot) const;              // 불투명도 배율 [0, 1]

private:
	std::vector<Slot> m_slots;   // 크기 = 칸 수 (처음 Spawn 때, capacity 가 바뀌면 비우고 다시 잡음)
	uint32_t m_oldest = 0;
	uint32_t m_count = 0;
};
