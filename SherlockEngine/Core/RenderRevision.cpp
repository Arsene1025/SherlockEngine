#include "pch.h"
#include "Core/RenderRevision.h"
#include <atomic>

namespace
{
	std::atomic<uint64_t> g_transformStamp{ 0 };
	std::atomic<uint64_t> g_structure{ 1 };
}

namespace RenderRevision
{
	uint64_t NextTransformStamp()
	{
		return g_transformStamp.fetch_add(1, std::memory_order_relaxed) + 1;
	}

	void BumpStructure()
	{
		g_structure.fetch_add(1, std::memory_order_relaxed);
	}

	uint64_t GetStructure()
	{
		return g_structure.load(std::memory_order_relaxed);
	}
}
