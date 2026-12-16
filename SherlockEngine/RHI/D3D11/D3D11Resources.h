#pragma once
#include "RHI/D3D11/D3D11Common.h"
#include "RHI/D3D11/D3D11Convert.h"
#include "RHI/ResourceDesc.h"
#include "RHI/BindingTypes.h"
#include "RHI/RenderPassTypes.h"
#include "RHI/GraphicsConfig.h"
#include "Core/Log.h"
#include <string>
#include <vector>

// 풀에 들어가는 D3D11 리소스 항목. Device와 CommandList만 직접 다루고, 폴더 밖에서는 핸들만 봄.

struct D3D11Buffer
{
	BufferDesc desc;   // debugName은 아래 name으로 복사되고 여기서는 nullptr
	std::string name;
	// Dynamic 버퍼는 프레임 수만큼 복제함(GraphicsConfig.h 참고). 나머지는 [0]만 씀.
	ComPtr<ID3D11Buffer> buffers[kFrameCount];
	// 구조체 버퍼(BufferBind_ShaderResource)의 SRV. 복제본마다 하나, 처음 요청될 때 만듦.
	ComPtr<ID3D11ShaderResourceView> srvs[kFrameCount];
	// RWStructuredBuffer 뷰 (BufferBind_UnorderedAccess). Default 전용이라 복제본이 없음. 처음 요청될 때 만듦.
	ComPtr<ID3D11UnorderedAccessView> uav;
	// CommandList::Barrier(BufferHandle) 가 추적 (D3D11 에서는 검사용).
	// 프레임 끝에 Common 으로 돌아감 (D3D12 의 감쇠와 맞춤).
	ResourceState state = ResourceState::Common;

	ID3D11Buffer* Get(uint32_t frameIndex) const
	{
		const uint32_t slot = (desc.usage == BufferUsage::Dynamic) ? (frameIndex % kFrameCount) : 0;
		return buffers[slot].Get();
	}

	// HLSL StructuredBuffer<T> 로 읽는 뷰. 원소 수 = size / stride.
	// Raw 버퍼(BufferBind_Raw)면 ByteAddressBuffer 뷰: R32_TYPELESS + BUFFEREX RAW, 원소 = 4바이트 단위
	// (raw 뷰는 BUFFEREX 차원으로만 만들 수 있음).
	// raw 버퍼는 Default 전용이라 srvs[0] 하나뿐임.
	ID3D11ShaderResourceView* GetSRV(ID3D11Device* device, uint32_t frameIndex)
	{
		if (!(desc.bindFlags & BufferBind_ShaderResource)) return nullptr;
		if (desc.bindFlags & BufferBind_Raw)
		{
			if (!srvs[0] && buffers[0])
			{
				D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
				viewDesc.Format = DXGI_FORMAT_R32_TYPELESS;
				viewDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFEREX;
				viewDesc.BufferEx.FirstElement = 0;
				viewDesc.BufferEx.NumElements = desc.size / 4;
				viewDesc.BufferEx.Flags = D3D11_BUFFEREX_SRV_FLAG_RAW;
				const HRESULT hr = device->CreateShaderResourceView(buffers[0].Get(), &viewDesc, srvs[0].GetAddressOf());
				if (FAILED(hr))
				{
					Log::Error("raw 버퍼 SRV 생성 실패 (%s). %s", name.c_str(), Log::HrToString(hr).c_str());
				}
			}
			return srvs[0].Get();
		}
		if (desc.stride == 0) return nullptr;
		const uint32_t slot = (desc.usage == BufferUsage::Dynamic) ? (frameIndex % kFrameCount) : 0;
		if (!srvs[slot] && buffers[slot])
		{
			D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
			viewDesc.Format = DXGI_FORMAT_UNKNOWN;   // 구조체 버퍼는 포맷이 없음 (stride 가 원소 크기)
			viewDesc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
			viewDesc.Buffer.FirstElement = 0;
			viewDesc.Buffer.NumElements = desc.size / desc.stride;
			const HRESULT hr = device->CreateShaderResourceView(buffers[slot].Get(), &viewDesc, srvs[slot].GetAddressOf());
			if (FAILED(hr))
			{
				Log::Error("구조체 버퍼 SRV 생성 실패 (%s). %s", name.c_str(), Log::HrToString(hr).c_str());
			}
		}
		return srvs[slot].Get();
	}

	// HLSL RWStructuredBuffer<T> 로 쓰는 뷰. 원소 수 = size / stride.
	// Raw 버퍼면 RWByteAddressBuffer 뷰: R32_TYPELESS + UAV_FLAG_RAW, 원소 = 4바이트 단위.
	ID3D11UnorderedAccessView* GetUAV(ID3D11Device* device)
	{
		const bool raw = (desc.bindFlags & BufferBind_Raw) != 0;
		if (!(desc.bindFlags & BufferBind_UnorderedAccess) || (!raw && desc.stride == 0) || !buffers[0]) return nullptr;
		if (!uav)
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC viewDesc = {};
			viewDesc.Format = raw ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_UNKNOWN;
			viewDesc.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
			viewDesc.Buffer.FirstElement = 0;
			viewDesc.Buffer.NumElements = raw ? desc.size / 4 : desc.size / desc.stride;
			viewDesc.Buffer.Flags = raw ? D3D11_BUFFER_UAV_FLAG_RAW : 0;
			const HRESULT hr = device->CreateUnorderedAccessView(buffers[0].Get(), &viewDesc, uav.GetAddressOf());
			if (FAILED(hr))
			{
				Log::Error("구조체 버퍼 UAV 생성 실패 (%s). %s", name.c_str(), Log::HrToString(hr).c_str());
			}
		}
		return uav.Get();
	}
};

// 깊이 포맷의 세 가지 형태. 깊이 텍스처를 셰이더에서도 읽으려면(그림자 맵) 리소스는 TYPELESS로
// 만들고 DSV는 D32_FLOAT, SRV는 R32_FLOAT 로 봄. 같은 비트를 두 방식으로 해석하는 것임.
// D3D12도 규칙이 정확히 같음.
namespace D3D11DepthFormat
{
	inline bool IsDepth(DXGI_FORMAT f)
	{
		return f == DXGI_FORMAT_D32_FLOAT || f == DXGI_FORMAT_D24_UNORM_S8_UINT;
	}
	inline DXGI_FORMAT Typeless(DXGI_FORMAT f)
	{
		switch (f)
		{
		case DXGI_FORMAT_D32_FLOAT:         return DXGI_FORMAT_R32_TYPELESS;
		case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24G8_TYPELESS;
		default:                            return f;
		}
	}
	inline DXGI_FORMAT ShaderView(DXGI_FORMAT f)
	{
		switch (f)
		{
		case DXGI_FORMAT_D32_FLOAT:         return DXGI_FORMAT_R32_FLOAT;
		case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
		default:                            return f;
		}
	}
}

struct D3D11Texture
{
	TextureDesc desc;
	std::string name;
	ComPtr<ID3D11Texture2D> texture;
	bool typeless = false;                         // 깊이 + SRV: 리소스가 TYPELESS 로 만들어짐
	ResourceState state = ResourceState::Common;   // CommandList::Barrier 가 추적 (D3D11 에서는 검사용)

	// 뷰는 처음 요청될 때 만듦. bindFlags에 없는 뷰를 요청하면 nullptr를 돌려줌.
	ComPtr<ID3D11RenderTargetView> rtv;       // desc.format 그대로
	ComPtr<ID3D11RenderTargetView> rtvSrgb;   // *_UNORM_SRGB 뷰. 이 뷰로 백버퍼에 쓰면 하드웨어가 선형→sRGB로 인코딩함
	ComPtr<ID3D11DepthStencilView> dsv;
	ComPtr<ID3D11DepthStencilView> dsvReadOnly;   // READ_ONLY_DEPTH(|STENCIL). 같은 텍스처의 SRV 와 동시에 바인딩 가능
	ComPtr<ID3D11ShaderResourceView> srv;
	std::vector<ComPtr<ID3D11UnorderedAccessView>> uavs;   // 밉 레벨마다 하나 (TextureBind_UnorderedAccess). 처음 요청될 때 만듦

	// srgbView=true 면 같은 텍스처의 sRGB 포맷 뷰를 돌려줌. 스왑체인 백버퍼는 UNORM으로 만들고
	// 씬은 sRGB 뷰에, ImGui는 UNORM 뷰에 그림 (flip 모델에서는 백버퍼 자체를 sRGB로 만들 수 없음).
	ID3D11RenderTargetView* GetRTV(ID3D11Device* device, bool srgbView = false)
	{
		if (!texture || !(desc.bindFlags & TextureBind_RenderTarget)) return nullptr;
		ComPtr<ID3D11RenderTargetView>& target = srgbView ? rtvSrgb : rtv;
		if (!target)
		{
			HRESULT hr;
			if (srgbView || typeless)
			{
				// TYPELESS 리소스(씬 뷰)에는 뷰 포맷을 명시해야 함.
				D3D11_RENDER_TARGET_VIEW_DESC viewDesc = {};
				viewDesc.Format = srgbView ? ToSrgb(D3D11Convert::ToDXGI(desc.format)) : D3D11Convert::ToDXGI(desc.format);
				viewDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
				hr = device->CreateRenderTargetView(texture.Get(), &viewDesc, target.GetAddressOf());
			}
			else
			{
				hr = device->CreateRenderTargetView(texture.Get(), nullptr, target.GetAddressOf());
			}
			if (FAILED(hr))
			{
				Log::Error("RTV 생성 실패 (%s, srgb=%d). %s", name.c_str(), srgbView ? 1 : 0, Log::HrToString(hr).c_str());
			}
		}
		return target.Get();
	}

	ID3D11DepthStencilView* GetDSV(ID3D11Device* device)
	{
		if (!dsv && texture && (desc.bindFlags & TextureBind_DepthStencil))
		{
			HRESULT hr;
			if (typeless)
			{
				// TYPELESS 리소스에는 뷰 포맷을 명시해야 함.
				D3D11_DEPTH_STENCIL_VIEW_DESC viewDesc = {};
				viewDesc.Format = D3D11Convert::ToDXGI(desc.format);
				viewDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
				hr = device->CreateDepthStencilView(texture.Get(), &viewDesc, dsv.GetAddressOf());
			}
			else
			{
				hr = device->CreateDepthStencilView(texture.Get(), nullptr, dsv.GetAddressOf());
			}
			if (FAILED(hr))
			{
				Log::Error("DSV 생성 실패 (%s). %s", name.c_str(), Log::HrToString(hr).c_str());
			}
		}
		return dsv.Get();
	}

	// 읽기 전용 DSV (DepthAttachment::readOnly). 플래그를 넣어야 해서 nullptr desc 를 쓸 수 없음 — 포맷도 명시함.
	// 스텐실이 있는 포맷은 스텐실 평면도 읽기 전용으로 둠: 쓰기 가능 평면이 남으면 런타임이 같은 리소스의 SRV 를
	// 출력과 겹친다고 볼 수 있기 때문.
	ID3D11DepthStencilView* GetReadOnlyDSV(ID3D11Device* device)
	{
		if (!dsvReadOnly && texture && (desc.bindFlags & TextureBind_DepthStencil))
		{
			const DXGI_FORMAT format = D3D11Convert::ToDXGI(desc.format);
			D3D11_DEPTH_STENCIL_VIEW_DESC viewDesc = {};
			viewDesc.Format = format;
			viewDesc.ViewDimension = desc.sampleCount > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
			viewDesc.Flags = D3D11_DSV_READ_ONLY_DEPTH;
			if (format == DXGI_FORMAT_D24_UNORM_S8_UINT)
			{
				viewDesc.Flags |= D3D11_DSV_READ_ONLY_STENCIL;
			}
			const HRESULT hr = device->CreateDepthStencilView(texture.Get(), &viewDesc, dsvReadOnly.GetAddressOf());
			if (FAILED(hr))
			{
				Log::Error("읽기 전용 DSV 생성 실패 (%s). %s", name.c_str(), Log::HrToString(hr).c_str());
			}
		}
		return dsvReadOnly.Get();
	}

	ID3D11ShaderResourceView* GetSRV(ID3D11Device* device)
	{
		if (!srv && texture && (desc.bindFlags & TextureBind_ShaderResource))
		{
			HRESULT hr;
			if (typeless)
			{
				D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
				viewDesc.Format = D3D11DepthFormat::ShaderView(D3D11Convert::ToDXGI(desc.format));   // D32 → R32_FLOAT. 색상 TYPELESS 리소스는 원래 포맷(UNORM) 그대로
				viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
				viewDesc.Texture2D.MostDetailedMip = 0;
				viewDesc.Texture2D.MipLevels = desc.mipLevels;
				hr = device->CreateShaderResourceView(texture.Get(), &viewDesc, srv.GetAddressOf());
			}
			else if (desc.dimension == TextureDimension::TextureCube)
			{
				// 큐브. nullptr desc 로 만들면 TEXTURE2DARRAY 뷰가 되어 HLSL 의 TextureCube 와 맞지 않음 —
				// 차원을 명시해야 함.
				D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
				viewDesc.Format = D3D11Convert::ToDXGI(desc.format);
				viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
				viewDesc.TextureCube.MostDetailedMip = 0;
				viewDesc.TextureCube.MipLevels = desc.mipLevels;
				hr = device->CreateShaderResourceView(texture.Get(), &viewDesc, srv.GetAddressOf());
			}
			else if (desc.dimension == TextureDimension::TextureCubeArray)
			{
				// 큐브 배열 (HLSL TextureCubeArray). 면 6 × 큐브 수 장을 전부.
				D3D11_SHADER_RESOURCE_VIEW_DESC viewDesc = {};
				viewDesc.Format = D3D11Convert::ToDXGI(desc.format);
				viewDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
				viewDesc.TextureCubeArray.MostDetailedMip = 0;
				viewDesc.TextureCubeArray.MipLevels = desc.mipLevels;
				viewDesc.TextureCubeArray.First2DArrayFace = 0;
				viewDesc.TextureCubeArray.NumCubes = GetArraySize(desc) / 6;
				hr = device->CreateShaderResourceView(texture.Get(), &viewDesc, srv.GetAddressOf());
			}
			else
			{
				// nullptr desc = 텍스처 포맷 그대로, 모든 밉 레벨. sRGB 포맷이면 샘플링할 때 선형으로 변환됨.
				hr = device->CreateShaderResourceView(texture.Get(), nullptr, srv.GetAddressOf());
			}
			if (FAILED(hr))
			{
				Log::Error("SRV 생성 실패 (%s). %s", name.c_str(), Log::HrToString(hr).c_str());
			}
		}
		return srv.Get();
	}

	// 밉 레벨 하나를 가리키는 UAV. 2D 는 RWTexture2D, 큐브·큐브 배열은 그 밉의 모든 면을 가리키는 RWTexture2DArray
	// (z = 장 번호 6 × 큐브 + 면). CreateTexture 가 깊이·MSAA·sRGB 의 UAV 를 거부함.
	// TYPELESS 색상 리소스(RT + SRV 인 R8G8B8A8_UNORM)는 뷰 포맷을 원래 포맷(UNORM)으로 명시함.
	ID3D11UnorderedAccessView* GetUAV(ID3D11Device* device, uint32_t mip)
	{
		if (!texture || !(desc.bindFlags & TextureBind_UnorderedAccess) || mip >= desc.mipLevels) return nullptr;
		if (uavs.size() < desc.mipLevels)
		{
			uavs.resize(desc.mipLevels);
		}
		ComPtr<ID3D11UnorderedAccessView>& target = uavs[mip];
		if (!target)
		{
			D3D11_UNORDERED_ACCESS_VIEW_DESC viewDesc = {};
			viewDesc.Format = D3D11Convert::ToDXGI(desc.format);
			if (IsCubeDimension(desc.dimension))
			{
				viewDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2DARRAY;
				viewDesc.Texture2DArray.MipSlice = mip;
				viewDesc.Texture2DArray.FirstArraySlice = 0;
				viewDesc.Texture2DArray.ArraySize = GetArraySize(desc);
			}
			else
			{
				viewDesc.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
				viewDesc.Texture2D.MipSlice = mip;
			}
			const HRESULT hr = device->CreateUnorderedAccessView(texture.Get(), &viewDesc, target.GetAddressOf());
			if (FAILED(hr))
			{
				Log::Error("UAV 생성 실패 (%s, 밉 %u). %s", name.c_str(), mip, Log::HrToString(hr).c_str());
			}
		}
		return target.Get();
	}

private:
	static DXGI_FORMAT ToSrgb(DXGI_FORMAT format)
	{
		switch (format)
		{
		case DXGI_FORMAT_R8G8B8A8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
		case DXGI_FORMAT_B8G8R8A8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
		default:                         return format;
		}
	}
};

struct D3D11Shader
{
	ShaderStage stage = ShaderStage::Vertex;
	std::string name;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11ComputeShader> cs;
	std::vector<uint8_t> bytecode;   // 입력 레이아웃 생성(VS)과 리플렉션에 필요
};

// 컴퓨트 PSO. D3D11 에는 컴퓨트 상태 객체가 없어 셰이더 하나뿐임 — 레이아웃은 D3D12 의 루트 시그니처 자리라
// Desc(캐시 키)에만 들어감. 그래픽스 PSO 캐시와 세대를 같이 씀 (InvalidatePipelines 가 둘 다 무효화).
struct D3D11ComputePipeline
{
	ComputePipelineDesc desc;
	ComPtr<ID3D11ComputeShader> cs;
};

struct D3D11Sampler
{
	SamplerDesc desc;
	std::string name;
	ComPtr<ID3D11SamplerState> sampler;
};

// D3D11에는 루트 시그니처도 디스크립터 테이블도 없음. 선언을 그대로 보관해 두면
// CommandList::SetResourceSet 이 슬롯마다 개별 바인딩 호출로 풀어냄. D3D12 백엔드에서는
// 이 자리에 루트 시그니처 객체와 디스크립터 힙 오프셋이 들어옴.
struct D3D11BindingLayout
{
	BindingLayoutDesc desc;
	std::string name;
};

struct D3D11ResourceSet
{
	ResourceSetDesc desc;
	std::string name;
};
