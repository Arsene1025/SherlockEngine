#pragma once
#include <cstdint>
#include "RHI/Handle.h"
#include "RHI/ResourceDesc.h"   // ShaderStageMask

// 바인딩 레이아웃과 리소스 셋. D3D 헤더 없음.
//
// BindingLayout = "이 파이프라인은 어떤 슬롯을 쓰는가"의 선언.
//   D3D12의 루트 시그니처에 해당함. D3D11에서는 슬롯 번호표일 뿐임.
// ResourceSet   = 그 선언의 각 슬롯에 실제로 꽂는 핸들 목록.
//   D3D12의 디스크립터 테이블에 해당함. D3D11에서는 SetResourceSet이
//   슬롯마다 *SSetConstantBuffers / *SSetShaderResources 호출로 풀림.
//
// 갱신 빈도별로 셋을 나눔 (프레임 / 오브젝트 / 재질). D3D12에서 디스크립터
// 테이블을 빈도별로 분리하는 관례와 같고, 드로우 정렬(PSO → Material → Mesh)의
// 단위이기도 함.

enum class BindingType : uint8_t
{
	ConstantBuffer,          // b#  (CBV)
	ShaderResource,          // t#  (SRV) — 텍스처
	Sampler,                 // s#
	BufferResource,          // t#  (SRV) — 구조체 버퍼 (HLSL StructuredBuffer<T>). ResourceBinding::buffer 에 BufferBind_ShaderResource 버퍼를 꽂음
	UnorderedAccess,         // u#  (UAV) — 텍스처 (HLSL RWTexture2D<T>, 큐브·큐브 배열은 RWTexture2DArray<T>). ResourceBinding::texture + mip 에 TextureBind_UnorderedAccess 텍스처를 꽂음.
							 //       컴퓨트 스테이지 전용
							 //       (D3D11 의 PS UAV 는 OMSetRenderTargetsAndUnorderedAccessViews 가
							 //       따로 필요해 지원하지 않음)
	BufferUnorderedAccess,   // u# (UAV) — 구조체 버퍼 (HLSL RWStructuredBuffer<T>). ResourceBinding::buffer 에 BufferBind_UnorderedAccess
							 //       버퍼를 꽂음. 텍스처 UAV 와 같은 u# 공간·같은 상한(kMaxUavRegister), 컴퓨트 전용
	// 아래 둘은 뒤에 붙임 (기존 값의 번호를 바꾸지 않음).
	RawBufferResource,          // t# (SRV) — raw 버퍼 (HLSL ByteAddressBuffer). ResourceBinding::buffer 에 BufferBind_Raw | BufferBind_ShaderResource
								//       버퍼를 꽂음. 텍스처와 같은 t# 공간. 그래픽스·컴퓨트 어디서든 읽을 수 있음
	RawBufferUnorderedAccess,   // u# (UAV) — raw 버퍼 (HLSL RWByteAddressBuffer). ResourceBinding::buffer 에 BufferBind_Raw |
								//       BufferBind_UnorderedAccess 버퍼를 꽂음. 같은 u# 공간, 컴퓨트 전용 (간접 인자를 GPU 가 쓰는 경로)
};

// 버퍼를 꽂는 슬롯인가 (그 밖은 텍스처 또는 샘플러).
constexpr bool IsBufferBinding(BindingType type)
{
	return type == BindingType::ConstantBuffer || type == BindingType::BufferResource || type == BindingType::BufferUnorderedAccess ||
		type == BindingType::RawBufferResource || type == BindingType::RawBufferUnorderedAccess;
}

// UAV 슬롯인가 (텍스처·구조체 버퍼·raw 버퍼). 컴퓨트 전용 규칙과 u# 레지스터 공간 판정에 씀.
constexpr bool IsUavBinding(BindingType type)
{
	return type == BindingType::UnorderedAccess || type == BindingType::BufferUnorderedAccess || type == BindingType::RawBufferUnorderedAccess;
}

struct BindingSlot
{
	BindingType type = BindingType::ConstantBuffer;
	uint8_t stageMask = 0;   // ShaderStageMask_* 조합
	uint8_t reg = 0;         // 레지스터 번호 (b0의 0)
};

constexpr uint32_t kMaxBindingSlots = 24;   // 레이아웃 하나의 슬롯 수

// 레지스터 상한.
// CBV 와 샘플러는 D3D11 한도(14, 16) 그대로, SRV 는 D3D11 한도(128)보다 좁게 잡음
// (D3D11 커맨드 리스트가 스테이지마다 이 크기의 추적 배열을 가짐).
// SRV 는 캐릭터 재질이 t32(GB4)와 t33~t37(재질 텍스처 다섯 장)을 쓰면서 32 → 48
// (docs/features/character-materials/character-materials-plan.html 4.9).
//
// 레지스터 번호는 "한 PSO 가 쓰는 레이아웃들 안에서만" 겹치지 않으면 됨.
// 서로 다른 PSO(패스)는 같은 번호를 다른 용도로 써도 됨
// (예: G-buffer 를 읽는 라이팅 패스의 t0~t3 과 재질의 t0~t4).
// 그래서 패스가 늘어도 이 상한을 올릴 일은 드묾.
//
// D3D12 루트 시그니처는 64 DWORD 예산이 있음:
//   CBV 슬롯 하나          루트 CBV 2 DWORD
//   구조체 버퍼 슬롯 하나  루트 SRV 2 DWORD
//   SRV 테이블             셋마다 1 DWORD
//   샘플러 테이블          셋마다 1 DWORD
// 텍스처는 몇 장이든 셋마다 테이블 하나라 장수가 늘어도 예산을 더 쓰지 않고,
// 제약은 "한 PSO 의 CBV·구조체 버퍼 슬롯 수"에 걸림
// (예산 초과는 GetOrCreateRootLayout 이 에러로 알림).
constexpr uint8_t kMaxCbvRegister = 14;
constexpr uint8_t kMaxSrvRegister = 48;
constexpr uint8_t kMaxSamplerRegister = 16;
// UAV 는 D3D11.0 의 CS 슬롯 수 (D3D11_PS_CS_UAV_REGISTER_COUNT = 8). 64 는 D3D11.1 + FL11_1 이 필요한데 엔진은
// FL11_0 과 ID3D11DeviceContext 를 씀.
constexpr uint8_t kMaxUavRegister = 8;

struct BindingLayoutDesc
{
	BindingSlot slots[kMaxBindingSlots];
	uint8_t slotCount = 0;
	const char* debugName = nullptr;

	BindingLayoutDesc& Add(BindingType type, uint8_t stageMask, uint8_t reg)
	{
		if (slotCount < kMaxBindingSlots)
		{
			slots[slotCount++] = BindingSlot{ type, stageMask, reg };
		}
		return *this;
	}
};

// 슬롯 하나에 꽂는 리소스. 슬롯 타입에 따라 buffer / texture / sampler 중 하나만 사용함:
//   buffer   ConstantBuffer · BufferResource · BufferUnorderedAccess ·
//            RawBufferResource · RawBufferUnorderedAccess
//   texture  ShaderResource · UnorderedAccess
//   sampler  Sampler
// mip 은 UnorderedAccess 슬롯에서만 읽음: 그 밉 레벨 하나를 가리키는 UAV
// (밉마다 따로 쓰는 반사 프로브 프리필터 등).
// 큐브·큐브 배열은 그 밉의 모든 면 (z = 6 × 큐브 + 면).
struct ResourceBinding
{
	BufferHandle buffer;
	TextureHandle texture;
	SamplerHandle sampler;
	uint8_t mip = 0;
};

struct ResourceSetDesc
{
	BindingLayoutHandle layout;
	ResourceBinding bindings[kMaxBindingSlots];   // layout.slots[i] ↔ bindings[i]
	const char* debugName = nullptr;
};
