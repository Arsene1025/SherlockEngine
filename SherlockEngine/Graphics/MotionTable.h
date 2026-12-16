#pragma once
#include <DirectXMath.h>
#include <cstdint>
#include <vector>

// 속도 버퍼(모션 블러·TAA)의 "지난 프레임 오브젝트 상태" 표.
// Renderer::BuildDrawList 가 오브젝트마다 한 번 Exchange 를 불러 지난 프레임 값을 받아 가고 이번 값을 남김.
//
// 예전에는 std::unordered_map 두 벌(이번·지난)을 프레임마다 맞바꾸며
// 이번 벌을 clear() 하고 오브젝트마다 find + 삽입을 했음.
// 노드가 항목마다 따로 할당되므로 1.1만 개 씬에서 프레임마다
// 할당 1.1만 번·해제 1.1만 번 + 포인터 따라가기로 약 0.76 ms 가 들었고,
// 이 표로 바꾼 뒤 약 0.39 ms 로 줄어듦 (docs/report/builddrawlist-cpu-before-after.html 9-1).
// 여기서는 한 벌의 연속 배열에 값을 덮어쓰고 항목마다 "마지막으로 본 프레임"을 둬서,
// 할당 없이 오브젝트당 탐색 한 번으로 끝냄.
//
// 해시맵을 쓰던 이유는 그대로 지킴:
//   1) 키는 GameObject id — m_objects 순서는 프레임마다 바뀔 수 있으므로 순서가 아니라 id 로 찾음.
//   2) id 는 듬성듬성할 수 있음(씬 파일·Scene::SetObjectId) — 배열 번호로 쓰지 않고 해시함.
//      id 0 은 엔진에서 쓰지 않으므로 빈 칸 표시로 씀.
//   3) 지운 오브젝트는 저절로 빠짐 — "마지막으로 본 프레임"이 바로 전 프레임이 아니면 지난 값으로 쓰지 않음.
//      쌓이지 않게 EndFrame 이 가끔 정리함.
//   4) 씬 교체·카메라 컷은 Clear 함 (Renderer::ResetTemporalHistory).
class MotionTable
{
public:
	struct Value
	{
		DirectX::XMFLOAT4X4 world;   // 전치 (ObjectData::world 와 같은 관례)
		uint32_t paletteOffset = 0;  // 그 프레임의 팔레트 벡터(Renderer::m_motionPalettes) 안 위치
		uint32_t paletteCount = 0;
	};

	// BuildDrawList 시작에서 한 번. 프레임 번호는 이 표가 따로 셈 — BuildDrawList 를 건너뛴 프레임이 있어도
	// "지난 = 마지막으로 만든 목록"이라는 예전(두 벌 맞바꾸기) 뜻이 그대로임.
	void BeginFrame()
	{
		++m_frame;
		m_touched = 0;
	}

	// id 의 이번 값을 남기고, 지난 프레임에 같은 id 가 있었으면 그 값을 prev 에 넣고 true.
	// 처음 보거나 한 프레임 이상 빠졌다가 다시 나타났으면 false (호출한 쪽이 속도 0 으로 씀).
	// 한 프레임에 같은 id 를 두 번 부르면 두 번째는 false (예전 해시맵은 둘 다 지난 값을 받았음) —
	// Scene 이 id 를 유일하게 지키므로 일어나지 않음.
	bool Exchange(uint64_t id, const Value& now, Value& prev)
	{
		if ((m_count + 1) * 2 > m_keys.size())
		{
			Grow();
		}
		++m_touched;
		const size_t mask = m_keys.size() - 1;
		for (size_t i = Hash(id) & mask;; i = (i + 1) & mask)
		{
			Key& key = m_keys[i];
			if (key.id == id)
			{
				const bool hit = key.frame + 1 == m_frame;
				if (hit)
				{
					prev = m_values[i];
				}
				m_values[i] = now;
				key.frame = m_frame;
				return hit;
			}
			if (key.id == 0)
			{
				key = Key{ id, m_frame };
				m_values[i] = now;
				++m_count;
				return false;
			}
		}
	}

	// 그리기 목록 캐시 (Renderer::RebuildDrawList):
	// 캐시 프레임 동안 건너뛴 오브젝트의 값을 "바로 전 프레임에 쓴 것"으로 채움.
	// BeginFrame 전에 부름 — 다음 프레임의 Exchange 가 이 값을 지난 값으로 받음.
	// 이번 프레임 개수(m_touched)에는 넣지 않음.
	void Refresh(uint64_t id, const Value& value)
	{
		if ((m_count + 1) * 2 > m_keys.size())
		{
			Grow();
		}
		const size_t mask = m_keys.size() - 1;
		for (size_t i = Hash(id) & mask;; i = (i + 1) & mask)
		{
			Key& key = m_keys[i];
			if (key.id == id || key.id == 0)
			{
				if (key.id == 0)
				{
					++m_count;
				}
				key = Key{ id, m_frame };
				m_values[i] = value;
				return;
			}
		}
	}
	// RebuildDrawList 끝에서 한 번 (목록 캐시를 다시 쓴 프레임에는 부르지 않음).
	// 표의 항목이 64개를 넘고 이번 프레임에 본 수의 두 배도 넘으면 (지운 오브젝트가 쌓인 것),
	// 이번 프레임에 본 것만 남기고 다시 만듦 (많이 지운 직후에 한 번 일어나는 정도).
	void EndFrame()
	{
		if (m_count > 64 && m_count > m_touched * 2)
		{
			Rebuild(m_keys.size(), true);
		}
	}

	// 씬 교체·카메라 컷: 모든 항목을 버림. 다음 프레임의 모든 오브젝트는 지난 값이 없음 (속도 0). 배열 용량은 남김.
	void Clear()
	{
		for (Key& key : m_keys)
		{
			key = Key{};
		}
		m_count = 0;
	}

	size_t GetCount() const { return m_count; }
	size_t GetCapacity() const { return m_keys.size(); }

private:
	struct Key
	{
		uint64_t id = 0;      // 0 = 빈 칸
		uint64_t frame = 0;   // 마지막으로 Exchange 된 프레임
	};

	static size_t Hash(uint64_t id)
	{
		// 64비트 곱셈 해시 (피보나치 해싱) 의 위쪽 비트를 아래로 섞음. 연속된 id 도 고르게 흩어짐.
		const uint64_t h = id * 0x9E3779B97F4A7C15ull;
		return static_cast<size_t>(h ^ (h >> 32));
	}

	void Grow()
	{
		Rebuild(m_keys.empty() ? 1024 : m_keys.size() * 2, false);
	}

	// 용량을 capacity 로 바꿔 다시 넣음. currentOnly 면 이번 프레임에 본 항목만 남김.
	void Rebuild(size_t capacity, bool currentOnly)
	{
		std::vector<Key> oldKeys;
		std::vector<Value> oldValues;
		oldKeys.swap(m_keys);
		oldValues.swap(m_values);
		m_keys.assign(capacity, Key{});
		m_values.resize(capacity);
		m_count = 0;
		const size_t mask = capacity - 1;
		for (size_t j = 0; j < oldKeys.size(); ++j)
		{
			const Key& key = oldKeys[j];
			if (key.id == 0 || (currentOnly && key.frame != m_frame))
			{
				continue;
			}
			size_t i = Hash(key.id) & mask;
			while (m_keys[i].id != 0)
			{
				i = (i + 1) & mask;
			}
			m_keys[i] = key;
			m_values[i] = oldValues[j];
			++m_count;
		}
	}

	std::vector<Key> m_keys;     // 용량 = 2 의 거듭제곱, 차지한 칸은 절반 이하 (선형 탐사가 짧게 끝나도록)
	std::vector<Value> m_values; // m_keys 와 같은 번호. 탐색은 키 배열만 훑고 찾은 칸에서만 값을 읽고 씀
	size_t m_count = 0;          // 차지한 칸 수 (지운 오브젝트의 낡은 항목 포함)
	size_t m_touched = 0;        // 이번 프레임에 Exchange 한 수
	uint64_t m_frame = 0;
};
