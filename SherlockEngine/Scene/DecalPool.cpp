#include "pch.h"
#include "Scene/DecalPool.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

namespace
{
	// 모든 풀이 함께 쓰는 순번 — 풀마다 따로 세면 순번이 겹쳐
	// 뷰 상한에서 풀 사이의 오래된 순서가 틀리고, 같은 순번이 함께 빠짐.
	// 메인 스레드에서만 Spawn 하므로 원자적일 필요 없음
	uint64_t g_nextSerial = 1;
}

DecalPool::DecalPool()
{
	size = XMFLOAT3(0.2f, 0.1f, 0.2f);   // 총자국 크기. 나머지 모양 기본값은 Decal 과 같음
}

void DecalPool::Reflect(PropertyVisitor& v)
{
	ReflectDecalLook(v, *this);
	v.Int("capacity", capacity);
	v.Float("lifetime", lifetime, 0.1f);
	v.Float("fadeTime", fadeTime, 0.05f);
}

uint32_t DecalPool::GetCapacity() const
{
	return static_cast<uint32_t>(std::clamp(capacity, 1, 256));
}

void DecalPool::Clear()
{
	m_oldest = 0;
	m_count = 0;
}

bool DecalPool::Spawn(const XMFLOAT3& position, const XMFLOAT3& normal, float rotation, float scale)
{
	const XMVECTOR n = XMLoadFloat3(&normal);
	const float length = XMVectorGetX(XMVector3Length(n));
	if (!(length > 1e-6f)) return false;
	const XMVECTOR up = n / length;
	// 기준 축: 노멀이 거의 수직 (바닥·천장) 이면 월드 Z, 아니면 월드 Y.
	// X = 노멀 × 기준 — 바닥 (0,1,0) 이면 X = (1,0,0),
	// 벽 (0,0,−1) 이면 X = (1,0,0)·Z = (0,1,0) 이라 텍스처 위쪽 (+Z) 이 월드 위쪽.
	const XMVECTOR reference = std::abs(XMVectorGetY(up)) > 0.999f ? XMVectorSet(0.0f, 0.0f, 1.0f, 0.0f) : XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f);
	XMVECTOR axisX = XMVector3Normalize(XMVector3Cross(up, reference));
	XMVECTOR axisZ = XMVector3Cross(axisX, up);
	if (rotation != 0.0f)
	{
		const float c = std::cos(rotation);
		const float s = std::sin(rotation);
		const XMVECTOR x = axisX * c + axisZ * s;
		axisZ = axisZ * c - axisX * s;
		axisX = x;
	}
	XMMATRIX basis = XMMatrixIdentity();
	basis.r[0] = XMVectorSetW(axisX, 0.0f);
	basis.r[1] = XMVectorSetW(up, 0.0f);
	basis.r[2] = XMVectorSetW(XMVector3Normalize(axisZ), 0.0f);
	const float s = (std::max)(scale, 0.0f);
	const XMFLOAT3 extent(
		(std::max)(std::clamp(size.x, 0.01f, 100.0f) * s, 1e-4f),
		(std::max)(std::clamp(size.y, 0.01f, 100.0f) * s, 1e-4f),
		(std::max)(std::clamp(size.z, 0.01f, 100.0f) * s, 1e-4f));

	const uint32_t slotCount = GetCapacity();
	if (m_slots.size() != slotCount)
	{
		m_slots.assign(slotCount, Slot{});
		Clear();
	}
	uint32_t index;
	if (m_count < slotCount)
	{
		index = (m_oldest + m_count) % slotCount;
		++m_count;
	}
	else
	{
		index = m_oldest;   // 가득 참: 가장 오래된 칸을 덮어씀
		m_oldest = (m_oldest + 1) % slotCount;
	}
	Slot& slot = m_slots[index];
	slot.box = Decal::MakeBox(basis, position, extent);
	slot.age = 0.0f;
	slot.serial = g_nextSerial++;
	return true;
}

void DecalPool::Update(float dt)
{
	if (!m_slots.empty() && m_slots.size() != GetCapacity())
	{
		m_slots.assign(GetCapacity(), Slot{});   // 재생 중 capacity 를 바꿈: 칸을 비우고 다시 잡음
		Clear();
	}
	if (m_count == 0) return;
	const uint32_t slotCount = static_cast<uint32_t>(m_slots.size());
	for (uint32_t i = 0; i < m_count; ++i)
	{
		m_slots[(m_oldest + i) % slotCount].age += dt;
	}
	// 수명이 모두 같으므로 오래된 칸부터 죽음
	while (lifetime > 0.0f && m_count > 0 && m_slots[m_oldest].age >= lifetime)
	{
		m_oldest = (m_oldest + 1) % slotCount;
		--m_count;
	}
}

float DecalPool::GetFade(const Slot& slot) const
{
	if (lifetime <= 0.0f || fadeTime <= 0.0f) return 1.0f;
	return std::clamp((lifetime - slot.age) / fadeTime, 0.0f, 1.0f);
}

SHERLOCK_BEHAVIOUR(DecalPool)
