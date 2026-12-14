#include "pch.h"
#include "DecalSpawnTest.h"
#include "Scene/DecalPool.h"
#include "Core/Log.h"

using namespace DirectX;

namespace
{
	struct Shot
	{
		XMFLOAT3 position;
		XMFLOAT3 normal;
		float rotation;
	};

	// 24발. 벽 격자 (4 × 3, 위 줄부터) → 벽 군집 (6발, 4 cm 안팎으로 겹침) → 바닥 줄 (6발)
	int MakeShots(Shot* shots)
	{
		int n = 0;
		const float xs[4] = { 5.3f, 6.1f, 6.9f, 7.7f };
		const float ys[3] = { 2.2f, 1.5f, 0.8f };
		for (int row = 0; row < 3; ++row)
		{
			for (int col = 0; col < 4; ++col)
			{
				shots[n] = Shot{ XMFLOAT3(xs[col], ys[row], 8.85f), XMFLOAT3(0.0f, 0.0f, -1.0f), 0.5f * static_cast<float>(n) };
				++n;
			}
		}
		const float dx[6] = { 0.0f, 0.04f, -0.03f, 0.05f, -0.05f, 0.01f };
		const float dy[6] = { 0.0f, 0.03f, 0.04f, -0.03f, -0.02f, -0.05f };
		for (int i = 0; i < 6; ++i)
		{
			shots[n] = Shot{ XMFLOAT3(6.5f + dx[i], 1.85f + dy[i], 8.85f), XMFLOAT3(0.0f, 0.0f, -1.0f), 1.1f * static_cast<float>(i) };
			++n;
		}
		for (int i = 0; i < 6; ++i)
		{
			shots[n] = Shot{ XMFLOAT3(5.0f + 0.5f * static_cast<float>(i), 0.0f, 7.6f), XMFLOAT3(0.0f, 1.0f, 0.0f), 0.0f };
			++n;
		}
		return n;
	}
}

void DecalSpawnTest::Reflect(PropertyVisitor& v)
{
	v.Int("everyFrames", everyFrames);
	v.Int("fillGrid", fillGrid);
	v.Bool("rotate", rotate);
}

void DecalSpawnTest::Start()
{
	m_frame = 0;
	m_shot = 0;
}

void DecalSpawnTest::Update(float)
{
	static Shot shots[32];
	static const int count = MakeShots(shots);
	DecalPool* pool = GetComponent<DecalPool>();
	if (pool == nullptr) return;
	if (fillGrid > 0)
	{
		if (m_shot > 0) return;
		const float half = 0.5f * static_cast<float>(fillGrid - 1);
		for (int row = 0; row < fillGrid; ++row)
		{
			for (int col = 0; col < fillGrid; ++col)
			{
				pool->Spawn(XMFLOAT3((static_cast<float>(col) - half) * 0.75f, 0.0f, 3.0f + (static_cast<float>(row) - half) * 0.75f), XMFLOAT3(0.0f, 1.0f, 0.0f), 0.0f);
			}
		}
		m_shot = fillGrid * fillGrid;
		Log::Info("DecalSpawnTest: 격자 %d발 (살아 있는 칸 %u)", m_shot, pool->GetAliveCount());
		return;
	}
	if (m_shot >= count) return;
	if (m_frame++ % (everyFrames > 0 ? everyFrames : 1) != 0) return;
	const Shot& shot = shots[m_shot++];
	pool->Spawn(shot.position, shot.normal, rotate ? shot.rotation : 0.0f);
	if (m_shot == count)
	{
		Log::Info("DecalSpawnTest: %d발 끝 (살아 있는 칸 %u)", count, pool->GetAliveCount());
	}
}

SHERLOCK_SCRIPT(DecalSpawnTest)
