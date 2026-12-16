#pragma once
#include "RHI/D3D12/D3D12Common.h"
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// 디스크립터 힙 하나 + 연속 범위 할당기.
//
// D3D11 은 뷰 객체(ID3D11*View)를 만들면 끝이지만, D3D12 의 뷰는 "디스크립터 힙 안의 슬롯"임.
// CPU 전용 힙(RTV·DSV·스테이징 SRV·스테이징 샘플러)에 뷰를 만들어 두고, 셰이더가 읽을 디스크립터는
// 셰이더 가시 힙(CBV/SRV/UAV 힙 하나, 샘플러 힙 하나)에 CopyDescriptorsSimple 로 복사함.
// ResourceSet 은 셰이더 가시 힙에서 연속 범위(디스크립터 테이블)를 영구적으로 할당받음.
//
// 할당기는 bump + free list(first-fit) 방식임.
// Free 는 주소 순으로 넣고 이웃 범위와 합침 — 합치지 않으면 크기가 다른 셋을 만들고 지우기를 되풀이할 때
// (파티클 용량 변경 · 텍스처 다시 읽기 · 리사이즈) 빈 조각에 들어가지 못해 bump 가 계속 자람.
// 끝(m_next)에 닿은 빈 범위는 bump 로 되돌림.
class D3D12DescriptorHeap
{
public:
	bool Init(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t capacity, bool shaderVisible, const wchar_t* name)
	{
		D3D12_DESCRIPTOR_HEAP_DESC desc = {};
		desc.Type = type;
		desc.NumDescriptors = capacity;
		desc.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		desc.NodeMask = 0;
		if (FAILED(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(m_heap.ReleaseAndGetAddressOf())))) return false;
		m_heap->SetName(name);
		m_type = type;
		m_capacity = capacity;
		m_shaderVisible = shaderVisible;
		m_increment = device->GetDescriptorHandleIncrementSize(type);
		m_cpuStart = m_heap->GetCPUDescriptorHandleForHeapStart();
		m_gpuStart = shaderVisible ? m_heap->GetGPUDescriptorHandleForHeapStart() : D3D12_GPU_DESCRIPTOR_HANDLE{};
		m_next = 0;
		m_peak = 0;
		m_used = 0;
		m_free.clear();
		return true;
	}

	void Release()
	{
		m_heap.Reset();
		m_free.clear();
		m_next = 0;
	}

	static constexpr uint32_t kInvalid = UINT32_MAX;

	// 연속된 슬롯 count 개를 할당함. 실패하면 kInvalid.
	uint32_t Allocate(uint32_t count = 1)
	{
		for (size_t i = 0; i < m_free.size(); ++i)
		{
			if (m_free[i].count >= count)
			{
				const uint32_t start = m_free[i].start;
				m_free[i].start += count;
				m_free[i].count -= count;
				if (m_free[i].count == 0)
				{
					m_free.erase(m_free.begin() + i);
				}
				m_used += count;
				return start;
			}
		}
		if (m_next + count > m_capacity) return kInvalid;
		const uint32_t start = m_next;
		m_next += count;
		m_peak = (std::max)(m_peak, m_next);
		m_used += count;
		return start;
	}

	void Free(uint32_t start, uint32_t count = 1)
	{
		if (start == kInvalid || count == 0) return;
		m_used -= count;
		// 주소 순 자리에 넣고 앞뒤 범위와 붙어 있으면 합침
		size_t i = 0;
		while (i < m_free.size() && m_free[i].start < start) ++i;
		m_free.insert(m_free.begin() + i, Range{ start, count });
		if (i + 1 < m_free.size() && m_free[i].start + m_free[i].count == m_free[i + 1].start)
		{
			m_free[i].count += m_free[i + 1].count;
			m_free.erase(m_free.begin() + i + 1);
		}
		if (i > 0 && m_free[i - 1].start + m_free[i - 1].count == m_free[i].start)
		{
			m_free[i - 1].count += m_free[i].count;
			m_free.erase(m_free.begin() + i);
			--i;
		}
		// 맨 끝 빈 범위는 bump 로 되돌림
		if (!m_free.empty() && m_free.back().start + m_free.back().count == m_next)
		{
			m_next = m_free.back().start;
			m_free.pop_back();
		}
	}

	D3D12_CPU_DESCRIPTOR_HANDLE Cpu(uint32_t index) const
	{
		D3D12_CPU_DESCRIPTOR_HANDLE h = m_cpuStart;
		h.ptr += static_cast<SIZE_T>(index) * m_increment;
		return h;
	}

	D3D12_GPU_DESCRIPTOR_HANDLE Gpu(uint32_t index) const
	{
		D3D12_GPU_DESCRIPTOR_HANDLE h = m_gpuStart;
		h.ptr += static_cast<UINT64>(index) * m_increment;
		return h;
	}

	ID3D12DescriptorHeap* Get() const { return m_heap.Get(); }
	D3D12_DESCRIPTOR_HEAP_TYPE GetType() const { return m_type; }
	uint32_t GetIncrement() const { return m_increment; }
	uint32_t GetUsed() const { return m_used; }   // 지금 할당된 슬롯 수
	uint32_t GetPeak() const { return m_peak; }   // bump 가 닿은 가장 높은 위치 (필요한 용량의 상한)
	uint32_t GetCapacity() const { return m_capacity; }

private:
	struct Range
	{
		uint32_t start;
		uint32_t count;
	};

	ComPtr<ID3D12DescriptorHeap> m_heap;
	D3D12_DESCRIPTOR_HEAP_TYPE m_type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	uint32_t m_capacity = 0;
	uint32_t m_increment = 0;
	uint32_t m_next = 0;
	uint32_t m_peak = 0;
	uint32_t m_used = 0;
	bool m_shaderVisible = false;
	D3D12_CPU_DESCRIPTOR_HANDLE m_cpuStart = {};
	D3D12_GPU_DESCRIPTOR_HANDLE m_gpuStart = {};
	std::vector<Range> m_free;
};
