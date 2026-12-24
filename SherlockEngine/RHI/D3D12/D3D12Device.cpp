#include "pch.h"
#include "RHI/D3D12/D3D12Device.h"
#include "RHI/D3D12/D3D12Convert.h"
#include "Core/Log.h"
#include <chrono>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <algorithm>
#include <cstring>
#include <format>   // C++20: 디버그 이름 조립

namespace
{
	void ErrorOnce(bool& flag, const char* message)
	{
		if (flag) return;
		flag = true;
		Log::Error("%s", message);
	}

	// 레지스터 문자. 텍스처와 구조체 버퍼는 같은 t# 공간을 씀.
	char RegisterClassOf(BindingType type)
	{
		switch (type)
		{
		case BindingType::ConstantBuffer:           return 'b';
		case BindingType::Sampler:                  return 's';
		case BindingType::UnorderedAccess:          return 'u';
		case BindingType::BufferUnorderedAccess:    return 'u';
		case BindingType::RawBufferUnorderedAccess: return 'u';
		default:                                    return 't';   // ShaderResource · BufferResource · RawBufferResource
		}
	}

	D3D12_SHADER_VISIBILITY VisibilityOf(uint8_t stageMask)
	{
		if (stageMask == ShaderStageMask_Vertex) return D3D12_SHADER_VISIBILITY_VERTEX;
		if (stageMask == ShaderStageMask_Pixel) return D3D12_SHADER_VISIBILITY_PIXEL;
		return D3D12_SHADER_VISIBILITY_ALL;
	}

	std::wstring ToWide(const std::string& utf8)
	{
		if (utf8.empty()) return L"";
		const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
		std::wstring wide(length > 0 ? length - 1 : 0, L'\0');
		if (length > 1)
		{
			MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &wide[0], length);
		}
		return wide;
	}
}

// ------------------------------------------------------------------ 수명

bool D3D12Device::Init(const RHI::DeviceDesc& desc)
{
	m_mainWindow = static_cast<HWND>(desc.windowHandle);
	m_screenWidth = desc.width;
	m_screenHeight = desc.height;
	m_debugLayer = desc.enableDebugLayer;

	if (!InitDevice(desc.enableDebugLayer, desc.enableGpuValidation)) return false;
	if (!InitSwapChain()) return false;
	if (!InitFrameResources()) return false;
	m_commandList.Init(this);
	CreateIndirectSignatures();   // 실패해도 초기화는 계속함 (간접 호출만 안 됨)
	if (!CreateTimestampResources()) return false;
	CreatePipelineStatsResources();
	if (FAILED(m_factory->EnumAdapterByLuid(m_device->GetAdapterLuid(), IID_PPV_ARGS(m_adapter3.GetAddressOf()))))
	{
		m_adapter3.Reset();   // 비디오 메모리 표시만 안 나옴
	}
	if (!CreateBackBufferTextures()) return false;
	return true;
}

void D3D12Device::CreateIndirectSignatures()
{
	// 인자가 draw / dispatch 하나뿐이고 루트 상수·루트 디스크립터를 바꾸지 않으므로 루트 시그니처는 nullptr 이어야 함
	// (CreateCommandSignature 는 시그니처가 루트 인자를 바꿀 때만 루트 시그니처를 요구함). 그래서 어떤 PSO 와도 같이 씀.
	// ByteStride 는 인자 하나의 크기 — 간접 호출은 항상 1개(MaxCommandCount 1)라 다음 인자 간격은 쓰이지 않음.
	D3D12_INDIRECT_ARGUMENT_DESC drawArg = {};
	drawArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
	D3D12_COMMAND_SIGNATURE_DESC drawDesc = {};
	drawDesc.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);   // 16: {VertexCountPerInstance, InstanceCount, StartVertex, StartInstance}
	drawDesc.NumArgumentDescs = 1;
	drawDesc.pArgumentDescs = &drawArg;
	HRESULT hr = m_device->CreateCommandSignature(&drawDesc, nullptr, IID_PPV_ARGS(m_drawIndirectSignature.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateCommandSignature (draw) 실패. DrawInstancedIndirect 를 쓸 수 없음. %s", Log::HrToString(hr).c_str());
	}
	else
	{
		SetDebugName(m_drawIndirectSignature.Get(), "DrawIndirectSignature");
	}

	D3D12_INDIRECT_ARGUMENT_DESC drawIndexedArg = {};
	drawIndexedArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
	D3D12_COMMAND_SIGNATURE_DESC drawIndexedDesc = {};
	drawIndexedDesc.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);   // 20: {IndexCount, InstanceCount, StartIndex, BaseVertex, StartInstance}
	drawIndexedDesc.NumArgumentDescs = 1;
	drawIndexedDesc.pArgumentDescs = &drawIndexedArg;
	hr = m_device->CreateCommandSignature(&drawIndexedDesc, nullptr, IID_PPV_ARGS(m_drawIndexedIndirectSignature.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateCommandSignature (draw indexed) 실패. DrawIndexedInstancedIndirect 를 쓸 수 없음. %s", Log::HrToString(hr).c_str());
	}
	else
	{
		SetDebugName(m_drawIndexedIndirectSignature.Get(), "DrawIndexedIndirectSignature");
	}

	D3D12_INDIRECT_ARGUMENT_DESC dispatchArg = {};
	dispatchArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
	D3D12_COMMAND_SIGNATURE_DESC dispatchDesc = {};
	dispatchDesc.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);   // 12: {X, Y, Z}
	dispatchDesc.NumArgumentDescs = 1;
	dispatchDesc.pArgumentDescs = &dispatchArg;
	hr = m_device->CreateCommandSignature(&dispatchDesc, nullptr, IID_PPV_ARGS(m_dispatchIndirectSignature.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateCommandSignature (dispatch) 실패. DispatchIndirect 를 쓸 수 없음. %s", Log::HrToString(hr).c_str());
	}
	else
	{
		SetDebugName(m_dispatchIndirectSignature.Get(), "DispatchIndirectSignature");
	}
}

void D3D12Device::SetDebugName(ID3D12Object* object, const std::string& name)
{
#if defined(_DEBUG)
	if (object == nullptr || name.empty()) return;
	object->SetName(ToWide(name).c_str());
#else
	(void)object;
	(void)name;
#endif
}

bool D3D12Device::InitDevice(bool debugLayer, bool gpuValidation)
{
	UINT factoryFlags = 0;
#if defined(_DEBUG)
	if (debugLayer)
	{
		// Debug Layer 는 항상 켬 (API 사용 오류 검증).
		// GPU 기반 검증(GBV)은 옵션 — 배리어 누락·디스크립터 오용을 셰이더 실행 시점에 잡아내지만,
		// 셰이더마다 검증 코드를 끼워 넣느라 첫 프레임 직전에 1 분 넘게 멈추고 프레임도 수십 배 느려짐.
		// 상용 엔진처럼 필요할 때만 켬: engine.ini 의 engine.gpuvalidation 또는 --gpu-validation=1.
		ComPtr<ID3D12Debug> debug;
		if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf()))))
		{
			debug->EnableDebugLayer();
			ComPtr<ID3D12Debug1> debug1;
			if (SUCCEEDED(debug.As(&debug1)))
			{
				debug1->SetEnableGPUBasedValidation(gpuValidation ? TRUE : FALSE);
				debug1->SetEnableSynchronizedCommandQueueValidation(TRUE);
			}
			else if (gpuValidation)
			{
				Log::Warn("ID3D12Debug1 을 얻지 못해 GPU 기반 검증을 켜지 못함.");
			}
			factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
			Log::Info("D3D12 디버그 레이어 켬. GPU 기반 검증 %s (engine.gpuvalidation / --gpu-validation=1).", gpuValidation ? "켬" : "끔");
		}
	}
#else
	(void)debugLayer;
	(void)gpuValidation;
#endif

	HRESULT hr = CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(m_factory.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateDXGIFactory2 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}

	// 하드웨어 어댑터(WARP 제외) 중 FL 11_0 을 지원하는 첫 번째 어댑터를 고름.
	ComPtr<IDXGIAdapter1> adapter;
	for (UINT i = 0; m_factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND; ++i)
	{
		DXGI_ADAPTER_DESC1 ad = {};
		adapter->GetDesc1(&ad);
		if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
		if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(m_device.GetAddressOf()))))
		{
			Log::Info("D3D12 어댑터: %s", Log::ToUtf8(ad.Description).c_str());
			break;
		}
	}
	if (!m_device)
	{
		Log::Error("D3D12CreateDevice 실패: FL 11_0 하드웨어 어댑터가 없음.");
		return false;
	}
	SetDebugName(m_device.Get(), "D3D12Device");

#if defined(_DEBUG)
	if (SUCCEEDED(m_device.As(&m_infoQueue)))
	{
		// 클리어 값 불일치 경고: 스왑체인 백버퍼에는 최적화 클리어 값을 줄 수 없으므로 항상 발생함.
		// 성능 힌트일 뿐이라 걸러냄.
		D3D12_MESSAGE_ID denyIds[] = {
			D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE,
			D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE,
		};
		D3D12_INFO_QUEUE_FILTER filter = {};
		filter.DenyList.NumIDs = ARRAYSIZE(denyIds);
		filter.DenyList.pIDList = denyIds;
		m_infoQueue->AddStorageFilterEntries(&filter);
	}
#endif

	D3D12_COMMAND_QUEUE_DESC qd = {};
	qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
	qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
	qd.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
	qd.NodeMask = 0;
	hr = m_device->CreateCommandQueue(&qd, IID_PPV_ARGS(m_queue.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateCommandQueue 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}
	SetDebugName(m_queue.Get(), "DirectQueue");

	ComPtr<IDXGIFactory5> factory5;
	if (SUCCEEDED(m_factory.As(&factory5)))
	{
		BOOL allowTearing = FALSE;
		if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof(allowTearing))))
		{
			m_tearingSupported = (allowTearing != FALSE);
		}
	}
	m_swapChainFlags = m_tearingSupported ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
	return true;
}

bool D3D12Device::InitSwapChain()
{
	// D3D11 과 같은 flip 모델. 차이: pDevice 자리에 커맨드 큐가 들어가고, 백버퍼가 3장임.
	DXGI_SWAP_CHAIN_DESC1 sd = {};
	sd.Width = m_screenWidth;
	sd.Height = m_screenHeight;
	sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	sd.SampleDesc.Count = 1;
	sd.SampleDesc.Quality = 0;
	sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = kBackBufferCount;
	sd.Scaling = DXGI_SCALING_STRETCH;
	sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
	sd.Flags = m_swapChainFlags;

	ComPtr<IDXGISwapChain1> swapChain1;
	HRESULT hr = m_factory->CreateSwapChainForHwnd(m_queue.Get(), m_mainWindow, &sd, nullptr, nullptr, swapChain1.GetAddressOf());
	if (FAILED(hr))
	{
		Log::Error("CreateSwapChainForHwnd() 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}
	if (FAILED(swapChain1.As(&m_swapChain)))
	{
		Log::Error("IDXGISwapChain3 얻기 실패.");
		return false;
	}
	m_factory->MakeWindowAssociation(m_mainWindow, DXGI_MWA_NO_ALT_ENTER);
	Log::Info("스왑체인: FLIP_DISCARD, 버퍼 %u, tearing %s", kBackBufferCount, m_tearingSupported ? "지원" : "미지원");
	return true;
}

bool D3D12Device::InitFrameResources()
{
	HRESULT hr;
	for (uint32_t i = 0; i < kFrameCount; ++i)
	{
		hr = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(m_allocators[i].GetAddressOf()));
		if (FAILED(hr))
		{
			Log::Error("CreateCommandAllocator 실패. %s", Log::HrToString(hr).c_str());
			return false;
		}
		SetDebugName(m_allocators[i].Get(), std::format("FrameAllocator[{}]", i));   // C++20 std::format
	}
	hr = m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_allocators[0].Get(), nullptr, IID_PPV_ARGS(m_list.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateCommandList 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}
	m_list->Close();   // BeginFrame 에서 Reset 으로 다시 엶
	SetDebugName(m_list.Get(), "FrameCommandList");

	hr = m_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(m_fence.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateFence 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}
	m_fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	if (m_fenceEvent == nullptr)
	{
		Log::Error("CreateEvent 실패.");
		return false;
	}

	hr = m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(m_uploadAllocator.GetAddressOf()));
	if (FAILED(hr)) return false;
	hr = m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, m_uploadAllocator.Get(), nullptr, IID_PPV_ARGS(m_uploadList.GetAddressOf()));
	if (FAILED(hr)) return false;
	m_uploadList->Close();
	SetDebugName(m_uploadList.Get(), "UploadCommandList");

	// 업로드 링: 프레임 슬롯마다 UPLOAD 힙 버퍼 하나, 영구 매핑.
	// Dynamic 버퍼의 UpdateBuffer 가 여기서 조각을 할당받음.
	for (uint32_t i = 0; i < kFrameCount; ++i)
	{
		if (!CreateUploadRing(m_rings[i], i, kUploadRingSize)) return false;
	}

	// 디스크립터 힙
	if (!m_rtvHeap.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 64, false, L"RTVHeap")) return false;
	// DSV: 깊이 텍스처마다 쓰기용 + (읽기 전용 깊이 패스에 쓰면) 읽기 전용 한 칸.
	// 리사이즈는 해제가 미뤄져 옛것과 새것이 잠시 겹침.
	if (!m_dsvHeap.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 32, false, L"DSVHeap")) return false;
	// 스테이징 SRV: 텍스처마다 한 칸 (CPU 전용이라 크게 잡아도 GPU 메모리를 쓰지 않음).
	// 셰이더 가시 SRV: ResourceSet 테이블을 영구로 잡음 (재질 · 파티클 이미터마다 셋 7개 · 후처리).
	// 이전 크기(셰이더 가시 4096 · 스테이징 1024)는 큰 씬(DockToCarrier)에서 모자랐음 —
	// 셰이더 가시 힙은 칸당 32 B 라 65536 칸 = 2 MB.
	// 리소스 바인딩 티어 1 의 셰이더 가시 힙 한도는 1,000,000. 끝날 때 최대 사용량을 로그로 남김.
	if (!m_srvStaging.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 16384, false, L"SRVStaging")) return false;
	if (!m_samplerStaging.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 64, false, L"SamplerStaging")) return false;
	if (!m_srvHeap.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 65536, true, L"SRVHeap(GPU)")) return false;
	// 셰이더 가시 샘플러: 셋마다 자기 샘플러를 복사해 둠 (같은 프리셋도 셋마다 따로).
	// 256 은 DockToCarrier 에서 가득 참 — 2048 이 D3D12 한도 (D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE).
	if (!m_samplerHeap.Init(m_device.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE, true, L"SamplerHeap(GPU)")) return false;
	// 빈 SRV 한 칸 (스테이징 힙이 가득 찼을 때 GetSRV 가 돌려주는 대체 — 셰이더가 읽으면 0)
	{
		m_nullSrv = m_srvStaging.Allocate(1);
		D3D12_SHADER_RESOURCE_VIEW_DESC vd = {};
		vd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		vd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		vd.Texture2D.MipLevels = 1;
		m_device->CreateShaderResourceView(nullptr, &vd, m_srvStaging.Cpu(m_nullSrv));
	}

	Log::Info("D3D12 프레임 자원: 프레임 %u개 동시 진행, 업로드 링 %llu MB/프레임, 셰이더 가시 힙 SRV %u / 샘플러 %u", kFrameCount, kUploadRingSize / (1024 * 1024), m_srvHeap.GetCapacity(), m_samplerHeap.GetCapacity());
	return true;
}

void D3D12Device::WaitForGpu()
{
	if (!m_queue || !m_fence) return;
	const uint64_t value = m_nextFenceValue++;
	m_queue->Signal(m_fence.Get(), value);
	if (m_fence->GetCompletedValue() < value)
	{
		m_fence->SetEventOnCompletion(value, m_fenceEvent);
		WaitForSingleObject(m_fenceEvent, INFINITE);
	}
}

void D3D12Device::ReleaseGarbage(uint32_t slot)
{
	Garbage& g = m_garbage[slot];
	for (const DescriptorFree& f : g.descriptors)
	{
		f.heap->Free(f.start, f.count);
	}
	g.descriptors.clear();
	g.objects.clear();   // ComPtr 해제
}

void D3D12Device::DeferRelease(ComPtr<ID3D12Object> object)
{
	if (object)
	{
		m_garbage[m_frameIndex].objects.push_back(std::move(object));
	}
}

void D3D12Device::DeferFree(D3D12DescriptorHeap* heap, uint32_t start, uint32_t count)
{
	if (heap && start != D3D12DescriptorHeap::kInvalid && count > 0)
	{
		m_garbage[m_frameIndex].descriptors.push_back(DescriptorFree{ heap, start, count });
	}
}

void D3D12Device::ReleaseDevice()
{
	if (!m_device) return;
	FlushUploads();
	WaitForGpu();
	ShutdownImGui();

	// GPU 가 유휴 상태이므로 전부 즉시 해제함. 순서: 풀·캐시 → 지연 목록 → 힙 → 프레임 자원 → 스왑체인 → 큐 → 장치.
	m_pipelines.Clear(*this);
	m_rootLayouts.clear();
	m_resourceSets.Clear();
	m_bindingLayouts.Clear();
	m_shaders.Clear();
	m_samplers.Clear();
	m_textures.Clear();
	m_buffers.Clear();
	for (uint32_t i = 0; i < kFrameCount; ++i)
	{
		ReleaseGarbage(i);
	}
	for (TextureHandle& h : m_backBuffers)
	{
		h = TextureHandle{};
	}
	m_uploadKeepAlive.clear();

	m_timestampHeap.Reset();
	m_statsHeap.Reset();
	m_statsReadback.Reset();
	m_adapter3.Reset();
	m_timestampReadback.Reset();
	m_readbackBuffer.Reset();
	m_drawIndirectSignature.Reset();
	m_drawIndexedIndirectSignature.Reset();
	m_dispatchIndirectSignature.Reset();
	m_rtvHeap.Release();
	m_dsvHeap.Release();
	if (m_srvHeap.Get() != nullptr)
	{
		Log::Info("D3D12 디스크립터 힙 최대 사용: 셰이더 가시 SRV %u / %u, 스테이징 SRV %u / %u, 셰이더 가시 샘플러 %u / %u",
			m_srvHeap.GetPeak(), m_srvHeap.GetCapacity(), m_srvStaging.GetPeak(), m_srvStaging.GetCapacity(), m_samplerHeap.GetPeak(), m_samplerHeap.GetCapacity());
	}
	m_srvStaging.Release();
	m_samplerStaging.Release();
	m_srvHeap.Release();
	m_samplerHeap.Release();

	for (uint32_t i = 0; i < kFrameCount; ++i)
	{
		if (m_rings[i].resource && m_rings[i].mapped)
		{
			m_rings[i].resource->Unmap(0, nullptr);
		}
		m_rings[i].resource.Reset();
		m_rings[i].mapped = nullptr;
		m_allocators[i].Reset();
	}
	m_uploadList.Reset();
	m_uploadAllocator.Reset();
	m_list.Reset();
	m_fence.Reset();
	if (m_fenceEvent)
	{
		CloseHandle(m_fenceEvent);
		m_fenceEvent = nullptr;
	}
	m_swapChain.Reset();
	m_queue.Reset();

#if defined(_DEBUG)
	{
		ComPtr<ID3D12DebugDevice> debugDevice;
		if (SUCCEEDED(m_device.As(&debugDevice)))
		{
			debugDevice->ReportLiveDeviceObjects(D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL);
		}
		DumpDebugLayerMessages();
	}
#endif
	m_infoQueue.Reset();
	m_device.Reset();
	m_factory.Reset();
}

void D3D12Device::DumpDebugLayerMessages()
{
#if defined(_DEBUG)
	if (!m_infoQueue) return;
	const UINT64 count = m_infoQueue->GetNumStoredMessages();
	std::vector<char> buffer;
	for (UINT64 i = 0; i < count; ++i)
	{
		SIZE_T length = 0;
		if (FAILED(m_infoQueue->GetMessage(i, nullptr, &length)) || length == 0) continue;
		buffer.resize(length);
		D3D12_MESSAGE* message = reinterpret_cast<D3D12_MESSAGE*>(buffer.data());
		if (FAILED(m_infoQueue->GetMessage(i, message, &length))) continue;
		switch (message->Severity)
		{
		case D3D12_MESSAGE_SEVERITY_CORRUPTION:
		case D3D12_MESSAGE_SEVERITY_ERROR:
			Log::Error("D3D12: %.*s", static_cast<int>(message->DescriptionByteLength), message->pDescription);
			break;
		case D3D12_MESSAGE_SEVERITY_WARNING:
			Log::Warn("D3D12: %.*s", static_cast<int>(message->DescriptionByteLength), message->pDescription);
			break;
		default:
			Log::Info("D3D12: %.*s", static_cast<int>(message->DescriptionByteLength), message->pDescription);
			break;
		}
	}
	m_infoQueue->ClearStoredMessages();
#endif
}

// ------------------------------------------------------------------ 동기 업로드 / 링

bool D3D12Device::RecordUpload(const std::function<void(ID3D12GraphicsCommandList*)>& record, ComPtr<ID3D12Resource> keepAlive)
{
	if (!m_uploadListOpen)
	{
		// 실패를 조용히 넘기면 리소스가 COPY_DEST 상태로 남아 뒤늦게 검증 오류로만 드러나므로 여기서 알림.
		HRESULT hr = m_uploadAllocator->Reset();
		if (SUCCEEDED(hr))
		{
			hr = m_uploadList->Reset(m_uploadAllocator.Get(), nullptr);
		}
		if (FAILED(hr))
		{
			Log::Error("업로드 커맨드 리스트 Reset 실패. 초기 데이터가 올라가지 않음. %s", Log::HrToString(hr).c_str());
			return false;
		}
		m_uploadListOpen = true;
	}
	record(m_uploadList.Get());
	if (keepAlive)
	{
		m_uploadKeepAlive.push_back(std::move(keepAlive));
	}
	// 묶음 밖(로드 시점의 단발 생성)이면 지금 실행하고 기다림. 묶음 안이면 EndResourceUploads 가 한 번에 함.
	if (m_uploadBatchDepth == 0)
	{
		FlushUploads();
	}
	return true;
}

void D3D12Device::FlushUploads()
{
	if (!m_uploadListOpen) return;
	m_uploadListOpen = false;
	if (FAILED(m_uploadList->Close()))
	{
		Log::Error("업로드 커맨드 리스트 Close 실패.");
		m_uploadKeepAlive.clear();
		return;
	}
	ID3D12CommandList* lists[] = { m_uploadList.Get() };
	m_queue->ExecuteCommandLists(1, lists);
	// 큐는 명령을 순서대로 실행하므로 이 펜스까지 기다리면 업로드도 끝난 것임.
	// 프레임 커맨드 리스트는 EndFrame 에서 그 뒤에 제출되므로,
	// 같은 프레임의 드로우가 이 리소스를 읽어도 순서가 맞음.
	WaitForGpu();
	m_uploadKeepAlive.clear();   // GPU 가 복사를 끝냈으므로 원본을 놓아도 됨
}

void D3D12Device::BeginResourceUploads()
{
	++m_uploadBatchDepth;
}

void D3D12Device::EndResourceUploads()
{
	if (m_uploadBatchDepth == 0)
	{
		static bool warned = false;
		ErrorOnce(warned, "EndResourceUploads : 짝이 맞는 BeginResourceUploads 가 없음.");
		return;
	}
	if (--m_uploadBatchDepth == 0)
	{
		FlushUploads();
	}
}

bool D3D12Device::CreateUploadRing(UploadRing& ring, uint32_t slot, uint64_t capacity)
{
	const D3D12_HEAP_PROPERTIES heap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
	const D3D12_RESOURCE_DESC rd = D3D12Convert::BufferDesc(capacity);
	ComPtr<ID3D12Resource> resource;
	const HRESULT hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(resource.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("업로드 링 생성 실패 (%llu MB). %s", capacity / (1024 * 1024), Log::HrToString(hr).c_str());
		return false;
	}
	SetDebugName(resource.Get(), std::format("UploadRing[{}]", slot));
	const D3D12_RANGE noRead = { 0, 0 };
	void* mapped = nullptr;
	if (FAILED(resource->Map(0, &noRead, &mapped))) return false;
	ring.resource = std::move(resource);
	ring.mapped = static_cast<uint8_t*>(mapped);
	ring.base = ring.resource->GetGPUVirtualAddress();
	ring.capacity = capacity;
	ring.offset = 0;
	return true;
}

uint8_t* D3D12Device::AllocateUpload(uint32_t size, D3D12_GPU_VIRTUAL_ADDRESS& outAddress)
{
	UploadRing& ring = m_rings[m_frameIndex];
	uint64_t aligned = (ring.offset + 255) & ~255ull;   // 루트 CBV 는 256 바이트 정렬
	if (aligned + size > ring.capacity)
	{
		// 가득 참: 두 배 이상 큰 링으로 바꿈. 갱신을 버리면 셰이더가 낡은 주소를 읽어 GPU 가 멈출 수 있음.
		// 이번 프레임에 이미 나눠 준 조각은 옛 링을 가리키므로 옛 링은 이 프레임의 펜스가 지난 뒤에 해제함.
		uint64_t capacity = ring.capacity * 2;
		while (capacity < size)
		{
			capacity *= 2;
		}
		const ComPtr<ID3D12Resource> old = ring.resource;
		if (!CreateUploadRing(ring, m_frameIndex, capacity)) return nullptr;
		DeferRelease(old);
		Log::Warn("D3D12 업로드 링 확장 : 슬롯 %u, %llu MB (자주 나오면 kUploadRingSize 를 키울 것)", m_frameIndex, capacity / (1024 * 1024));
		aligned = 0;
	}
	outAddress = ring.base + aligned;
	ring.offset = aligned + size;
	if (ring.offset > ring.peak)
	{
		ring.peak = ring.offset;
	}
	return ring.mapped + aligned;
}

// ------------------------------------------------------------------ 프레임

uint32_t D3D12Device::BeginFrame()
{
	m_frameIndex = static_cast<uint32_t>(m_frameCounter % kFrameCount);

	// 이 슬롯을 마지막으로 쓴 프레임(N − kFrameCount)이 GPU 에서 끝날 때까지 기다림.
	// D3D11 에서는 드라이버 안에서 하던 대기임.
	m_fenceWaitMs = 0.0f;
	if (m_fenceValues[m_frameIndex] != 0 && m_fence->GetCompletedValue() < m_fenceValues[m_frameIndex])
	{
		const auto start = std::chrono::steady_clock::now();
		m_fence->SetEventOnCompletion(m_fenceValues[m_frameIndex], m_fenceEvent);
		WaitForSingleObject(m_fenceEvent, INFINITE);
		m_fenceWaitMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
	}
	ReleaseGarbage(m_frameIndex);       // 그 프레임이 쓰던 리소스·디스크립터를 이제 해제해도 됨
	ReadPipelineStats(m_frameIndex);
	ReadTimestamps(m_frameIndex);       // 그 프레임(N − kFrameCount)의 타임스탬프는 이제 리드백 버퍼에 있음
	m_rings[m_frameIndex].offset = 0;   // 그 프레임의 업로드 링도 재사용

	m_allocators[m_frameIndex]->Reset();
	m_list->Reset(m_allocators[m_frameIndex].Get(), nullptr);
	ID3D12DescriptorHeap* heaps[] = { m_srvHeap.Get(), m_samplerHeap.Get() };
	m_list->SetDescriptorHeaps(2, heaps);

	m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
	m_commandList.ResetStats();
	m_commandList.BeginFrame(m_list.Get());
	return m_frameIndex;
}

void D3D12Device::EndFrame()
{
	if (m_commandList.IsInRenderPass())
	{
		static bool warned = false;
		ErrorOnce(warned, "EndFrame : 렌더 패스가 열린 채 Present. EndRenderPass 를 빠뜨렸다.");
		m_commandList.EndRenderPass();
	}
	m_commandList.CloseOpenEvents();   // 열린 디버그 마커는 리스트를 Close 하기 전에 닫아야 함 (BeginEvent·EndEvent 짝은 리스트 안에서)
	if (m_uploadListOpen)
	{
		// 묶음을 닫지 않고 프레임을 끝냄. 이 프레임의 드로우가 업로드 결과를 읽으므로 먼저 제출해야 함.
		static bool warned = false;
		ErrorOnce(warned, "EndFrame : EndResourceUploads 를 빠뜨림. 남은 업로드를 지금 제출함.");
		m_uploadBatchDepth = 0;
		FlushUploads();
	}
	// 이번 슬롯에 기록된 타임스탬프를 리드백 버퍼로 Resolve 함. 기록하지 않은 쿼리는 Resolve 하지 않음.
	if (m_timestampHeap && m_timestampWritten[m_frameIndex] > 0)
	{
		m_list->ResolveQueryData(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * kMaxTimestamps, m_timestampWritten[m_frameIndex], m_timestampReadback.Get(), static_cast<UINT64>(m_frameIndex) * kMaxTimestamps * sizeof(uint64_t));
	}
	m_timestampFrame[m_frameIndex] = m_frameCounter;
	for (uint32_t i = 0; m_statsHeap && i < kMaxPipelineStats; ++i)
	{
		if (!m_statsWritten[m_frameIndex][i]) continue;
		const uint32_t index = m_frameIndex * kMaxPipelineStats + i;
		m_list->ResolveQueryData(m_statsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, index, 1, m_statsReadback.Get(), static_cast<UINT64>(index) * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS));
	}
	if (m_readbackRequested)
	{
		RecordBackBufferReadback();
	}
	m_list->Close();
	ID3D12CommandList* lists[] = { m_list.Get() };
	m_queue->ExecuteCommandLists(1, lists);
	m_commandList.ResetBufferStates();   // 실행이 끝나면 버퍼는 COMMON 으로 감쇠함. 다음 프레임의 배리어 before 가 맞도록

	const UINT flags = (!m_vsync && m_tearingSupported) ? DXGI_PRESENT_ALLOW_TEARING : 0;
	const auto presentStart = std::chrono::steady_clock::now();
	const HRESULT hr = m_swapChain->Present(m_vsync ? 1 : 0, flags);
	m_lastWaitMs = m_fenceWaitMs + std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - presentStart).count();
	if (FAILED(hr))
	{
		static bool warned = false;
		if (!warned)
		{
			warned = true;
			Log::Error("Present 실패. %s (DeviceRemoved: %s)", Log::HrToString(hr).c_str(), Log::HrToString(m_device->GetDeviceRemovedReason()).c_str());
		}
	}

	// 이 프레임의 끝을 펜스로 표시함. 같은 슬롯을 다시 쓰는 BeginFrame 이 이 값을 기다림.
	m_queue->Signal(m_fence.Get(), m_nextFenceValue);
	m_fenceValues[m_frameIndex] = m_nextFenceValue++;
	if (m_readbackPending)
	{
		FinishBackBufferReadback();   // GPU 를 기다려 픽셀을 읽음
	}

	DumpDebugLayerMessages();
	++m_frameCounter;
}

void D3D12Device::Resize(int width, int height)
{
	if (width <= 0 || height <= 0) return;
	if (!m_device || !m_swapChain) return;
	m_screenWidth = width;
	m_screenHeight = height;

	// 백버퍼 참조가 GPU 에도 CPU 에도 남아 있으면 안 됨. GPU 작업을 모두 끝낸 뒤 즉시 해제함.
	FlushUploads();
	WaitForGpu();
	for (uint32_t i = 0; i < kFrameCount; ++i)
	{
		ReleaseGarbage(i);
	}
	for (TextureHandle& h : m_backBuffers)
	{
		ReleaseTextureNow(h);
		h = TextureHandle{};
	}

	const HRESULT hr = m_swapChain->ResizeBuffers(kBackBufferCount, m_screenWidth, m_screenHeight, DXGI_FORMAT_UNKNOWN, m_swapChainFlags);
	if (FAILED(hr))
	{
		Log::Error("ResizeBuffers() 실패. %s", Log::HrToString(hr).c_str());
		return;
	}
	if (!CreateBackBufferTextures())
	{
		Log::Error("Resize 후 백버퍼 재생성 실패.");
	}
}

// ------------------------------------------------------------------ 버퍼

BufferHandle D3D12Device::CreateBuffer(const BufferDesc& descIn, const void* initialData)
{
	if (!m_device)
	{
		Log::Error("CreateBuffer : 장치가 없음.");
		return BufferHandle{};
	}
	if (descIn.size == 0)
	{
		Log::Error("CreateBuffer : 크기가 0 (%s).", descIn.debugName ? descIn.debugName : "");
		return BufferHandle{};
	}

	D3D12Buffer buffer;
	buffer.desc = descIn;
	buffer.desc.debugName = nullptr;
	buffer.name = descIn.debugName ? descIn.debugName : "";
	if (buffer.desc.bindFlags & BufferBind_Constant)
	{
		buffer.desc.size = (buffer.desc.size + 255) & ~255u;   // 루트 CBV: 256 바이트 정렬
	}

	// D3D11 백엔드와 같은 규칙 (ValidateBufferDesc).
	// Dynamic 은 리소스가 없는 링 조각이라 UAV·Raw·IndirectArgs 가 될 수 없음.
	// Raw·IndirectArgs 는 리소스 수준에서 할 일이 없음 —
	// raw 는 뷰(디스크립터)의 성질이고, 간접 인자는 상태로만 구분됨.
	if (const char* reason = ValidateBufferDesc(descIn))
	{
		Log::Error("CreateBuffer : %s (%s).", reason, buffer.name.c_str());
		return BufferHandle{};
	}
	const bool uav = (buffer.desc.bindFlags & BufferBind_UnorderedAccess) != 0;

	if (buffer.desc.usage == BufferUsage::Dynamic)
	{
		// 리소스 없음. UpdateBuffer 가 프레임 링에서 조각을 할당해 줌 (D3D11 의 WRITE_DISCARD 이름 바꾸기와 같은 역할).
		return m_buffers.Add(std::move(buffer));
	}

	const bool staging = (buffer.desc.usage == BufferUsage::Staging);
	const D3D12_HEAP_PROPERTIES heap = D3D12Convert::HeapProperties(staging ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_DEFAULT);
	const D3D12_RESOURCE_DESC rd = D3D12Convert::BufferDesc(buffer.desc.size, uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE);
	const D3D12_RESOURCE_STATES initial = staging ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COMMON;
	HRESULT hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, initial, nullptr, IID_PPV_ARGS(buffer.resource.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateBuffer 실패 (%s, %u바이트). %s", buffer.name.c_str(), buffer.desc.size, Log::HrToString(hr).c_str());
		return BufferHandle{};
	}
	SetDebugName(buffer.resource.Get(), buffer.name);
	buffer.gpuAddress = buffer.resource->GetGPUVirtualAddress();

	if (initialData != nullptr && !staging)
	{
		// 업로드 힙 스테이징 → CopyBufferRegion. 버퍼는 COMMON 에서 COPY_DEST 로 암묵적으로 승격되고
		// 실행이 끝나면 COMMON 으로 돌아오므로(decay) 배리어가 필요 없음.
		ComPtr<ID3D12Resource> upload;
		const D3D12_HEAP_PROPERTIES uploadHeap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const D3D12_RESOURCE_DESC uploadDesc = D3D12Convert::BufferDesc(buffer.desc.size);   // 업로드 힙은 UAV 플래그를 가질 수 없음
		hr = m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &uploadDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(upload.GetAddressOf()));
		if (FAILED(hr))
		{
			Log::Error("CreateBuffer : 업로드 버퍼 생성 실패 (%s). %s", buffer.name.c_str(), Log::HrToString(hr).c_str());
			return BufferHandle{};
		}
		void* mapped = nullptr;
		const D3D12_RANGE noRead = { 0, 0 };
		if (FAILED(upload->Map(0, &noRead, &mapped))) return BufferHandle{};
		std::memcpy(mapped, initialData, descIn.size);
		upload->Unmap(0, nullptr);
		ID3D12Resource* dst = buffer.resource.Get();
		ID3D12Resource* src = upload.Get();
		const uint64_t bytes = descIn.size;
		RecordUpload([dst, src, bytes](ID3D12GraphicsCommandList* list)
		{
			list->CopyBufferRegion(dst, 0, src, 0, bytes);
		}, upload);
	}
	return m_buffers.Add(std::move(buffer));
}

void D3D12Device::DestroyBuffer(BufferHandle handle)
{
	D3D12Buffer* buffer = m_buffers.Get(handle);
	if (buffer == nullptr) return;
	if (buffer->resource)
	{
		DeferRelease(buffer->resource);
	}
	m_buffers.Remove(handle);
}

void D3D12Device::UpdateBuffer(BufferHandle handle, const void* data, uint32_t size)
{
	static bool warnedInvalid = false;
	D3D12Buffer* buffer = m_buffers.Get(handle);
	if (buffer == nullptr || data == nullptr)
	{
		ErrorOnce(warnedInvalid, "UpdateBuffer : 유효하지 않은 핸들 또는 데이터.");
		return;
	}
	if (size > buffer->desc.size)
	{
		Log::Error("UpdateBuffer : 크기 초과 (%s, %u > %u).", buffer->name.c_str(), size, buffer->desc.size);
		return;
	}

	switch (buffer->desc.usage)
	{
	case BufferUsage::Dynamic:
	{
		D3D12_GPU_VIRTUAL_ADDRESS address = 0;
		uint8_t* dst = AllocateUpload(buffer->desc.size, address);
		if (dst == nullptr) return;
		std::memcpy(dst, data, size);
		buffer->gpuAddress = address;
		buffer->updatedFrame = m_frameCounter;
		break;
	}
	case BufferUsage::Default:
	{
		if (size != buffer->desc.size)
		{
			Log::Error("UpdateBuffer : Default 버퍼는 전체 크기로만 갱신할 수 있음 (%s, %u != %u).", buffer->name.c_str(), size, buffer->desc.size);
			return;
		}
		// 업로드는 별도 커맨드 리스트라 프레임 리스트가 기록 중인 상태와 섞이면 안 됨 —
		// UAV·간접 인자 버퍼는 Common 일 때만.
		if (IsStateTrackedBuffer(buffer->desc) && buffer->state != ResourceState::Common)
		{
			Log::Error("UpdateBuffer : 상태 추적 버퍼 '%s' 가 %s 상태 — Common 상태에서만 갱신할 수 있음.", buffer->name.c_str(), ToString(buffer->state));
			return;
		}
		// 드물게 쓰는 경로(Renderer 는 쓰지 않음). 동기 업로드로 정확성만 보장함.
		ComPtr<ID3D12Resource> upload;
		const D3D12_HEAP_PROPERTIES uploadHeap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const D3D12_RESOURCE_DESC rd = D3D12Convert::BufferDesc(buffer->desc.size);
		if (FAILED(m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(upload.GetAddressOf())))) return;
		void* mapped = nullptr;
		const D3D12_RANGE noRead = { 0, 0 };
		if (FAILED(upload->Map(0, &noRead, &mapped))) return;
		std::memcpy(mapped, data, size);
		upload->Unmap(0, nullptr);
		ID3D12Resource* dst = buffer->resource.Get();
		ID3D12Resource* src = upload.Get();
		const uint64_t bytes = size;
		RecordUpload([dst, src, bytes](ID3D12GraphicsCommandList* list)
		{
			list->CopyBufferRegion(dst, 0, src, 0, bytes);
		}, upload);
		break;
	}
	case BufferUsage::Staging:
		Log::Error("UpdateBuffer : Staging 버퍼는 이 경로로 갱신하지 않음 (%s).", buffer->name.c_str());
		break;
	}
}

// ------------------------------------------------------------------ 텍스처

TextureHandle D3D12Device::CreateTexture(const TextureDesc& descIn, std::span<const TextureSubresource> subresources)
{
	if (!m_device)
	{
		Log::Error("CreateTexture : 장치가 없음.");
		return TextureHandle{};
	}

	D3D12Texture texture;
	texture.desc = descIn;
	texture.desc.debugName = nullptr;
	texture.name = descIn.debugName ? descIn.debugName : "";

	const DXGI_FORMAT format = D3D12Convert::ToDXGI(descIn.format);
	const bool isDepth = (descIn.bindFlags & TextureBind_DepthStencil) != 0;
	const bool isSrv = (descIn.bindFlags & TextureBind_ShaderResource) != 0;
	const bool isRt = (descIn.bindFlags & TextureBind_RenderTarget) != 0;
	// 렌더 타깃 + SRV 인 UNORM 색 텍스처(에디터 씬 뷰)도 TYPELESS 로 만듦 —
	// sRGB RTV 와 UNORM SRV 를 함께 만들기 위함.
	const bool colorRtAndSrv = isRt && isSrv && format == DXGI_FORMAT_R8G8B8A8_UNORM;
	texture.typeless = (isDepth && isSrv && D3D12Convert::IsDepthFormat(format)) || colorRtAndSrv;

	// 큐브·큐브 배열은 정사각형이고 렌더 타깃·깊이가 될 수 없음 (ResourceDesc.h).
	// D3D12 에는 "큐브 리소스"가 따로 없고 면 6장(× 큐브 수)짜리 2D 배열임 —
	// 큐브라는 해석은 SRV(TEXTURECUBE / TEXTURECUBEARRAY) 가 붙임.
	// D3D11 처럼 리소스에 MISC 플래그를 다는 단계가 없음.
	const bool isCube = IsCubeDimension(descIn.dimension);
	const uint32_t arraySize = GetArraySize(descIn);
	if (isCube && (descIn.width != descIn.height || isRt || isDepth))
	{
		Log::Error("CreateTexture : 큐브 텍스처는 정사각형이고 렌더 타깃·깊이가 될 수 없음 (%s, %ux%u).", texture.name.c_str(), descIn.width, descIn.height);
		return TextureHandle{};
	}

	D3D12_RESOURCE_DESC rd = {};
	rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
	rd.Alignment = 0;
	rd.Width = descIn.width;
	rd.Height = descIn.height;
	rd.DepthOrArraySize = static_cast<UINT16>(arraySize);
	rd.MipLevels = static_cast<UINT16>(descIn.mipLevels);
	rd.Format = texture.typeless ? (isDepth ? D3D12Convert::DepthTypeless(format) : DXGI_FORMAT_R8G8B8A8_TYPELESS) : format;
	rd.SampleDesc.Count = descIn.sampleCount;
	rd.SampleDesc.Quality = 0;
	rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	rd.Flags = D3D12_RESOURCE_FLAG_NONE;
	if (isRt)
	{
		rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
	}
	if (isDepth)
	{
		rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
	}
	if (isDepth && !isSrv)
	{
		rd.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
	}
	if (descIn.bindFlags & TextureBind_UnorderedAccess)
	{
		// D3D11 백엔드와 같은 규칙 (ResourceDesc.h 의 CanBeUnorderedAccess).
		if (!CanBeUnorderedAccess(descIn))
		{
			Log::Error("CreateTexture : UAV 텍스처는 비깊이 · MSAA 없음 · 비 sRGB · 비압축이어야 함 (%s).", texture.name.c_str());
			return TextureHandle{};
		}
		// 포맷별 typed UAV 지원은 장치마다 다름 (D3D11 백엔드의 CheckFormatSupport 와 같은 검사).
		D3D12_FEATURE_DATA_FORMAT_SUPPORT support = { format, D3D12_FORMAT_SUPPORT1_NONE, D3D12_FORMAT_SUPPORT2_NONE };
		if (FAILED(m_device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
			!(support.Support1 & D3D12_FORMAT_SUPPORT1_TYPED_UNORDERED_ACCESS_VIEW))
		{
			Log::Error("CreateTexture : 이 장치는 포맷 %d 의 typed UAV 를 지원하지 않음 (%s).", static_cast<int>(format), texture.name.c_str());
			return TextureHandle{};
		}
		rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
	}

	// 최적화 클리어 값: 깊이 1.0. 매 프레임 이 값으로 클리어하므로 일치함.
	D3D12_CLEAR_VALUE clear = {};
	const D3D12_CLEAR_VALUE* pClear = nullptr;
	if (isDepth)
	{
		clear.Format = format;
		clear.DepthStencil.Depth = 1.0f;
		clear.DepthStencil.Stencil = 0;
		pClear = &clear;
	}
	else if (isRt)
	{
		clear.Format = format;
		clear.Color[3] = 1.0f;
		pClear = &clear;
	}

	// 초기 상태. 초기 데이터가 있으면 COPY_DEST, 깊이 전용(SRV 없음)이면 DEPTH_WRITE,
	// 그 외(그림자 맵·씬 깊이 포함)는 COMMON —
	// Renderer 의 첫 배리어가 Common → DepthWrite 임 (D3D11 의 상태 추적과 출발점이 같음).
	const bool hasInit = !subresources.empty();   // span: (nullptr, 0) 검사가 empty() 하나로
	D3D12_RESOURCE_STATES initial = D3D12_RESOURCE_STATE_COMMON;
	if (hasInit)
	{
		initial = D3D12_RESOURCE_STATE_COPY_DEST;
	}
	else if (isDepth && !isSrv)
	{
		initial = D3D12_RESOURCE_STATE_DEPTH_WRITE;
	}
	texture.state = (isDepth && !isSrv) ? ResourceState::DepthWrite : ResourceState::Common;

	const D3D12_HEAP_PROPERTIES heap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
	HRESULT hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, initial, pClear, IID_PPV_ARGS(texture.resource.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateTexture 실패 (%s, %ux%u, 밉 %u). %s", texture.name.c_str(), descIn.width, descIn.height, descIn.mipLevels, Log::HrToString(hr).c_str());
		return TextureHandle{};
	}
	SetDebugName(texture.resource.Get(), texture.name);

	if (hasInit)
	{
		// 서브리소스(면 × 밉)마다 하나. 순서는 서브리소스 인덱스 = mip + face × mipLevels —
		// GetCopyableFootprints 가 돌려주는 순서와 같음.
		const UINT count = descIn.mipLevels * arraySize;
		if (subresources.size() < count)
		{
			Log::Error("CreateTexture : 초기 데이터가 서브리소스 수(면 %u × 밉 %u)보다 적음 (%s, %zu < %u).", arraySize, descIn.mipLevels, texture.name.c_str(), subresources.size(), count);
			return TextureHandle{};
		}
		// 업로드 힙 → CopyTextureRegion(서브리소스마다) → 배리어.
		// D3D11 에서 D3D11_SUBRESOURCE_DATA[] 로 하던 초기화를 여기서는 이렇게 처리함.
		std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> layouts(count);
		std::vector<UINT> numRows(count);
		std::vector<UINT64> rowSizes(count);
		UINT64 totalBytes = 0;
		m_device->GetCopyableFootprints(&rd, 0, count, 0, layouts.data(), numRows.data(), rowSizes.data(), &totalBytes);

		ComPtr<ID3D12Resource> upload;
		const D3D12_HEAP_PROPERTIES uploadHeap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
		const D3D12_RESOURCE_DESC ud = D3D12Convert::BufferDesc(totalBytes);
		hr = m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(upload.GetAddressOf()));
		if (FAILED(hr))
		{
			Log::Error("CreateTexture : 업로드 버퍼 생성 실패 (%s). %s", texture.name.c_str(), Log::HrToString(hr).c_str());
			return TextureHandle{};
		}
		uint8_t* mapped = nullptr;
		const D3D12_RANGE noRead = { 0, 0 };
		if (FAILED(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)))) return TextureHandle{};
		for (UINT sub = 0; sub < count; ++sub)
		{
			const uint8_t* src = static_cast<const uint8_t*>(subresources[sub].data);
			uint8_t* dst = mapped + layouts[sub].Offset;
			for (UINT row = 0; row < numRows[sub]; ++row)
			{
				// 업로드 힙의 행 간격(RowPitch)은 256 바이트 정렬임. 원본 행 간격과 다르므로 행 단위로 복사함.
				std::memcpy(dst + static_cast<size_t>(row) * layouts[sub].Footprint.RowPitch, src + static_cast<size_t>(row) * subresources[sub].rowPitch, static_cast<size_t>(rowSizes[sub]));
			}
		}
		upload->Unmap(0, nullptr);

		ID3D12Resource* dstRes = texture.resource.Get();
		ID3D12Resource* srcRes = upload.Get();
		RecordUpload([&](ID3D12GraphicsCommandList* list)
		{
			for (UINT sub = 0; sub < count; ++sub)
			{
				D3D12_TEXTURE_COPY_LOCATION dst = {};
				dst.pResource = dstRes;
				dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
				dst.SubresourceIndex = sub;
				D3D12_TEXTURE_COPY_LOCATION src = {};
				src.pResource = srcRes;
				src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
				src.PlacedFootprint = layouts[sub];
				list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
			}
			const D3D12_RESOURCE_BARRIER barrier = D3D12Convert::TransitionBarrier(dstRes, D3D12_RESOURCE_STATE_COPY_DEST, D3D12Convert::ToD3D12(ResourceState::ShaderResource));
			list->ResourceBarrier(1, &barrier);
		}, upload);
		texture.state = ResourceState::ShaderResource;
	}

	return m_textures.Add(std::move(texture));
}

bool D3D12Device::UpdateTexture(TextureHandle handle, uint32_t x, uint32_t y, uint32_t width, uint32_t height, const void* data, uint32_t rowPitch)
{
	D3D12Texture* texture = m_textures.Get(handle);
	if (texture == nullptr || data == nullptr || width == 0 || height == 0) return false;
	const TextureDesc& desc = texture->desc;
	if (desc.dimension != TextureDimension::Texture2D || IsBlockCompressed(desc.format) || x + width > desc.width || y + height > desc.height)
	{
		Log::Error("UpdateTexture : 2D·비압축·범위 안만 됨 (%s, (%u,%u) %ux%u, 텍스처 %ux%u).", texture->name.c_str(), x, y, width, height, desc.width, desc.height);
		return false;
	}
	if (texture->state != ResourceState::ShaderResource)
	{
		Log::Error("UpdateTexture : ShaderResource 상태가 아님 (%s). 업로드 리스트의 배리어가 이 상태를 가정함.", texture->name.c_str());
		return false;
	}
	// 사각형 크기의 footprint (행 간격 256 바이트 정렬) 를 업로드 힙에 만들고 CopyTextureRegion 으로 (x, y) 에 복사.
	D3D12_RESOURCE_DESC box = texture->resource->GetDesc();
	box.Width = width;
	box.Height = height;
	box.MipLevels = 1;
	D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
	UINT numRows = 0;
	UINT64 rowSize = 0;
	UINT64 totalBytes = 0;
	m_device->GetCopyableFootprints(&box, 0, 1, 0, &layout, &numRows, &rowSize, &totalBytes);

	ComPtr<ID3D12Resource> upload;
	const D3D12_HEAP_PROPERTIES uploadHeap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
	const D3D12_RESOURCE_DESC ud = D3D12Convert::BufferDesc(totalBytes);
	HRESULT hr = m_device->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(upload.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("UpdateTexture : 업로드 버퍼 생성 실패 (%s). %s", texture->name.c_str(), Log::HrToString(hr).c_str());
		return false;
	}
	uint8_t* mapped = nullptr;
	const D3D12_RANGE noRead = { 0, 0 };
	if (FAILED(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped)))) return false;
	const uint8_t* src = static_cast<const uint8_t*>(data);
	for (UINT row = 0; row < numRows; ++row)
	{
		std::memcpy(mapped + layout.Offset + static_cast<size_t>(row) * layout.Footprint.RowPitch, src + static_cast<size_t>(row) * rowPitch, static_cast<size_t>(rowSize));
	}
	upload->Unmap(0, nullptr);

	ID3D12Resource* dstRes = texture->resource.Get();
	ID3D12Resource* srcRes = upload.Get();
	return RecordUpload([&](ID3D12GraphicsCommandList* list)
	{
		const D3D12_RESOURCE_BARRIER toCopy = D3D12Convert::TransitionBarrier(dstRes, D3D12Convert::ToD3D12(ResourceState::ShaderResource), D3D12_RESOURCE_STATE_COPY_DEST);
		list->ResourceBarrier(1, &toCopy);
		D3D12_TEXTURE_COPY_LOCATION dst = {};
		dst.pResource = dstRes;
		dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		dst.SubresourceIndex = 0;
		D3D12_TEXTURE_COPY_LOCATION srcLoc = {};
		srcLoc.pResource = srcRes;
		srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		srcLoc.PlacedFootprint = layout;
		list->CopyTextureRegion(&dst, x, y, 0, &srcLoc, nullptr);
		const D3D12_RESOURCE_BARRIER toRead = D3D12Convert::TransitionBarrier(dstRes, D3D12_RESOURCE_STATE_COPY_DEST, D3D12Convert::ToD3D12(ResourceState::ShaderResource));
		list->ResourceBarrier(1, &toRead);
	}, upload);
}

void D3D12Device::DestroyTexture(TextureHandle handle)
{
	D3D12Texture* texture = m_textures.Get(handle);
	if (texture == nullptr) return;
	// GPU 가 이전 프레임에서 아직 쓰고 있을 수 있음. 리소스와 디스크립터 모두 펜스가 지난 뒤에 해제함.
	if (texture->resource)
	{
		DeferRelease(texture->resource);
	}
	DeferFree(&m_rtvHeap, texture->rtv, 1);
	DeferFree(&m_rtvHeap, texture->rtvSrgb, 1);
	DeferFree(&m_dsvHeap, texture->dsv, 1);
	DeferFree(&m_dsvHeap, texture->dsvReadOnly, 1);
	DeferFree(&m_srvStaging, texture->srv, 1);
	DeferFree(&m_srvHeap, texture->srvVisible, 1);
	m_textures.Remove(handle);
}

void D3D12Device::ReleaseTextureNow(TextureHandle handle)
{
	D3D12Texture* texture = m_textures.Get(handle);
	if (texture == nullptr) return;
	m_rtvHeap.Free(texture->rtv, 1);
	m_rtvHeap.Free(texture->rtvSrgb, 1);
	m_dsvHeap.Free(texture->dsv, 1);
	m_dsvHeap.Free(texture->dsvReadOnly, 1);
	m_srvStaging.Free(texture->srv, 1);
	m_srvHeap.Free(texture->srvVisible, 1);
	m_textures.Remove(handle);   // ComPtr 즉시 해제
}

bool D3D12Device::CreateBackBufferTextures()
{
	for (uint32_t i = 0; i < kBackBufferCount; ++i)
	{
		D3D12Texture texture;
		const HRESULT hr = m_swapChain->GetBuffer(i, IID_PPV_ARGS(texture.resource.GetAddressOf()));
		if (FAILED(hr))
		{
			Log::Error("SwapChain 백버퍼 %u 가져오기 실패. %s", i, Log::HrToString(hr).c_str());
			return false;
		}
		texture.desc = TextureDesc{
			// C++20 지정 초기화. 리스트 초기화라 int → uint32_t 축소 변환에 static_cast 필요
			.width = static_cast<uint32_t>(m_screenWidth),
			.height = static_cast<uint32_t>(m_screenHeight),
			.format = Format::R8G8B8A8_UNORM,
			.mipLevels = 1,
			.bindFlags = TextureBind_RenderTarget,
			.sampleCount = 1,
		};
		texture.name = std::format("BackBuffer[{}]", i);
		texture.state = ResourceState::Present;   // 스왑체인 버퍼는 COMMON(=PRESENT) 상태로 시작함
		SetDebugName(texture.resource.Get(), texture.name);
		m_backBuffers[i] = m_textures.Add(std::move(texture));
	}
	m_backBufferIndex = m_swapChain->GetCurrentBackBufferIndex();
	return true;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::GetRTV(D3D12Texture& texture, bool srgbView)
{
	uint32_t& index = srgbView ? texture.rtvSrgb : texture.rtv;
	if (index == D3D12DescriptorHeap::kInvalid)
	{
		index = m_rtvHeap.Allocate(1);
		D3D12_RENDER_TARGET_VIEW_DESC vd = {};
		const DXGI_FORMAT format = D3D12Convert::ToDXGI(texture.desc.format);
		vd.Format = srgbView ? D3D12Convert::ToSrgb(format) : format;   // UNORM 백버퍼의 sRGB 뷰
		vd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
		vd.Texture2D.MipSlice = 0;
		vd.Texture2D.PlaneSlice = 0;
		m_device->CreateRenderTargetView(texture.resource.Get(), &vd, m_rtvHeap.Cpu(index));
	}
	return m_rtvHeap.Cpu(index);
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::GetDSV(D3D12Texture& texture)
{
	if (texture.dsv == D3D12DescriptorHeap::kInvalid)
	{
		texture.dsv = m_dsvHeap.Allocate(1);
		D3D12_DEPTH_STENCIL_VIEW_DESC vd = {};
		vd.Format = D3D12Convert::ToDXGI(texture.desc.format);   // TYPELESS 리소스라도 뷰 포맷은 D32_FLOAT
		vd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
		vd.Flags = D3D12_DSV_FLAG_NONE;
		vd.Texture2D.MipSlice = 0;
		m_device->CreateDepthStencilView(texture.resource.Get(), &vd, m_dsvHeap.Cpu(texture.dsv));
	}
	return m_dsvHeap.Cpu(texture.dsv);
}

bool D3D12Device::GetReadOnlyDSV(D3D12Texture& texture, D3D12_CPU_DESCRIPTOR_HANDLE& out)
{
	// 처음 요청될 때 만듦 — DSV 힙(32칸)을 읽기 전용 깊이 패스에 쓰는 텍스처만 한 칸 더 씀.
	if (texture.dsvReadOnly == D3D12DescriptorHeap::kInvalid)
	{
		const uint32_t index = m_dsvHeap.Allocate(1);
		if (index == D3D12DescriptorHeap::kInvalid)
		{
			static bool warned = false;   // 패스마다 다시 시도하므로 로그는 한 번만
			if (!warned)
			{
				Log::Error("읽기 전용 DSV 할당 실패 — DSV 힙 부족 (%s).", texture.name.c_str());
			}
			warned = true;
			return false;
		}
		texture.dsvReadOnly = index;
		const DXGI_FORMAT format = D3D12Convert::ToDXGI(texture.desc.format);
		D3D12_DEPTH_STENCIL_VIEW_DESC vd = {};
		vd.Format = format;   // TYPELESS 리소스라도 뷰 포맷은 깊이 포맷
		vd.ViewDimension = texture.desc.sampleCount > 1 ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
		// 스텐실 평면도 읽기 전용: DEPTH_READ 상태에서는 두 평면 모두 쓸 수 없음.
		vd.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
		if (format == DXGI_FORMAT_D24_UNORM_S8_UINT)
		{
			vd.Flags |= D3D12_DSV_FLAG_READ_ONLY_STENCIL;
		}
		vd.Texture2D.MipSlice = 0;
		m_device->CreateDepthStencilView(texture.resource.Get(), &vd, m_dsvHeap.Cpu(texture.dsvReadOnly));
	}
	out = m_dsvHeap.Cpu(texture.dsvReadOnly);
	return true;
}

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Device::GetSRV(D3D12Texture& texture)
{
	if (texture.srv == D3D12DescriptorHeap::kInvalid)
	{
		texture.srv = m_srvStaging.Allocate(1);
		if (texture.srv == D3D12DescriptorHeap::kInvalid)
		{
			// 스테이징 힙이 가득 참 — 잘못된 핸들을 쓰지 않고 빈 SRV(검정)를 돌려줌. 다음에 다시 시도
			static bool warned = false;
			if (!warned) Log::Error("GetSRV : 스테이징 SRV 힙 부족 (%u 칸). 이 텍스처는 빈 SRV 로 읽힘.", m_srvStaging.GetCapacity());
			warned = true;
			return m_srvStaging.Cpu(m_nullSrv);
		}
		D3D12_SHADER_RESOURCE_VIEW_DESC vd = {};
		const DXGI_FORMAT format = D3D12Convert::ToDXGI(texture.desc.format);
		vd.Format = texture.typeless ? D3D12Convert::DepthShaderView(format) : format;   // D32 → R32_FLOAT
		vd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		if (texture.desc.dimension == TextureDimension::TextureCube)
		{
			// 면 6장짜리 2D 배열 리소스를 큐브로 읽는 뷰. HLSL TextureCube 와 짝임.
			vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
			vd.TextureCube.MostDetailedMip = 0;
			vd.TextureCube.MipLevels = texture.desc.mipLevels;
			vd.TextureCube.ResourceMinLODClamp = 0.0f;
		}
		else if (texture.desc.dimension == TextureDimension::TextureCubeArray)
		{
			// 큐브 배열 (HLSL TextureCubeArray). 면 6 × 큐브 수 장을 전부.
			vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
			vd.TextureCubeArray.MostDetailedMip = 0;
			vd.TextureCubeArray.MipLevels = texture.desc.mipLevels;
			vd.TextureCubeArray.First2DArrayFace = 0;
			vd.TextureCubeArray.NumCubes = GetArraySize(texture.desc) / 6;
			vd.TextureCubeArray.ResourceMinLODClamp = 0.0f;
		}
		else
		{
			vd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			vd.Texture2D.MostDetailedMip = 0;
			vd.Texture2D.MipLevels = texture.desc.mipLevels;
			vd.Texture2D.PlaneSlice = 0;
			vd.Texture2D.ResourceMinLODClamp = 0.0f;
		}
		m_device->CreateShaderResourceView(texture.resource.Get(), &vd, m_srvStaging.Cpu(texture.srv));
	}
	return m_srvStaging.Cpu(texture.srv);
}

// ------------------------------------------------------------------ 샘플러 / 셰이더 / PSO

SamplerHandle D3D12Device::CreateSampler(const SamplerDesc& descIn)
{
	if (!m_device) return SamplerHandle{};
	D3D12Sampler sampler;
	sampler.desc = descIn;
	sampler.desc.debugName = nullptr;
	sampler.name = descIn.debugName ? descIn.debugName : "";
	sampler.staging = m_samplerStaging.Allocate(1);
	if (sampler.staging == D3D12DescriptorHeap::kInvalid)
	{
		Log::Error("CreateSampler : 스테이징 샘플러 힙이 가득 참 (%s).", sampler.name.c_str());
		return SamplerHandle{};
	}
	D3D12_SAMPLER_DESC sd = {};
	sd.Filter = D3D12Convert::ToD3D12(descIn.filter);
	sd.AddressU = D3D12Convert::ToD3D12(descIn.addressU);
	sd.AddressV = D3D12Convert::ToD3D12(descIn.addressV);
	sd.AddressW = D3D12Convert::ToD3D12(descIn.addressW);
	sd.MipLODBias = descIn.mipLodBias;
	sd.MaxAnisotropy = descIn.maxAnisotropy;
	// 비교 필터가 아니면 ComparisonFunc 는 무시되지만 Debug Layer 가 "의도가 아닐 것"이라 경고함.
	// 그래서 NEVER 로 채워 둠.
	sd.ComparisonFunc = (descIn.filter == SamplerFilter::Comparison) ? D3D12Convert::ToD3D12(descIn.compareFunc) : D3D12_COMPARISON_FUNC_NEVER;
	std::memcpy(sd.BorderColor, descIn.borderColor, sizeof(sd.BorderColor));
	sd.MinLOD = descIn.minLod;
	sd.MaxLOD = descIn.maxLod;
	m_device->CreateSampler(&sd, m_samplerStaging.Cpu(sampler.staging));
	return m_samplers.Add(std::move(sampler));
}

void D3D12Device::DestroySampler(SamplerHandle handle)
{
	D3D12Sampler* sampler = m_samplers.Get(handle);
	if (sampler == nullptr) return;
	DeferFree(&m_samplerStaging, sampler->staging, 1);
	m_samplers.Remove(handle);
}

ShaderHandle D3D12Device::CreateShader(const ShaderDesc& desc)
{
	if (desc.bytecode.empty())
	{
		Log::Error("CreateShader : 바이트코드가 비어 있음.");
		return ShaderHandle{};
	}
	// D3D12 에는 셰이더 객체가 없음. 바이트코드(DXBC)를 보관했다가 PSO 생성 시 넘김.
	// span 은 소유하지 않으므로 여기서 복사함.
	D3D12Shader shader;
	shader.stage = desc.stage;
	shader.name = desc.debugName ? desc.debugName : "";
	shader.bytecode.assign(desc.bytecode.begin(), desc.bytecode.end());
	return m_shaders.Add(std::move(shader));
}

void D3D12Device::DestroyShader(ShaderHandle handle)
{
	m_shaders.Remove(handle);   // PSO 는 바이트코드 사본을 이미 컴파일했으므로 참조가 남지 않음
}

PipelineHandle D3D12Device::CreatePipeline(const PipelineStateDesc& desc)
{
	return m_pipelines.GetOrCreate(*this, desc);
}

ComputePipelineHandle D3D12Device::CreateComputePipeline(const ComputePipelineDesc& desc)
{
	return m_pipelines.GetOrCreateCompute(*this, desc);
}

void D3D12Device::InvalidatePipelines()
{
	m_pipelines.Clear(*this);
}

std::shared_ptr<D3D12RootLayout> D3D12Device::GetOrCreateRootLayout(const BindingLayoutHandle* layouts, uint32_t layoutCount, bool compute)
{
	if (layoutCount > kMaxBindingSets)
	{
		Log::Error("루트 시그니처 : 셋이 너무 많음 (%u > %u).", layoutCount, kMaxBindingSets);
		return nullptr;
	}
	uint64_t key = 0xCBF29CE484222325ull ^ layoutCount ^ (compute ? 0x100ull : 0ull);
	for (uint32_t i = 0; i < layoutCount; ++i)
	{
		key = key * 1099511628211ull ^ layouts[i].index;
		key = key * 1099511628211ull ^ layouts[i].generation;
	}
	auto found = m_rootLayouts.find(key);
	if (found != m_rootLayouts.end())
	{
		// 해시가 같아도 조합이 다를 수 있음 — 핸들 배열로 다시 대조함. 다르면 새로 만들어 그 자리를 덮음
		// (기존 것을 쓰는 PSO 는 shared_ptr 로 붙들고 있으므로 안전함).
		const D3D12RootLayout& cached = *found->second;
		bool same = cached.setCount == layoutCount && cached.compute == compute;
		for (uint32_t i = 0; same && i < layoutCount; ++i)
		{
			same = cached.sets[i].layout == layouts[i];
		}
		if (same) return found->second;
		Log::Warn("루트 시그니처 : 캐시 키 충돌 (key %llx). 새로 만듦.", static_cast<unsigned long long>(key));
	}
	const uint8_t visibilityAll = compute ? ShaderStageMask_Compute : 0;
	auto visibility = [&](uint8_t stageMask)
	{
		return stageMask == visibilityAll ? D3D12_SHADER_VISIBILITY_ALL : VisibilityOf(stageMask);
	};

	// 한 PSO 의 셋끼리 같은 (종류, 레지스터)를 같은 스테이지에 선언하면 루트 시그니처를 만들 수 없음.
	// 서로 다른 PSO 는 같은 번호를 다른 용도로 써도 되므로, 이 검사는 레이아웃이 아니라 조합(PSO) 단위임.
	for (uint32_t a = 0; a < layoutCount; ++a)
	{
		const D3D12BindingLayout* la = m_bindingLayouts.Get(layouts[a]);
		for (uint32_t b = a + 1; la != nullptr && b < layoutCount; ++b)
		{
			const D3D12BindingLayout* lb = m_bindingLayouts.Get(layouts[b]);
			if (lb == nullptr) continue;
			for (uint32_t i = 0; i < la->desc.slotCount; ++i)
			{
				for (uint32_t j = 0; j < lb->desc.slotCount; ++j)
				{
					const BindingSlot& x = la->desc.slots[i];
					const BindingSlot& y = lb->desc.slots[j];
					if (RegisterClassOf(x.type) == RegisterClassOf(y.type) && x.reg == y.reg && (x.stageMask & y.stageMask) != 0)
					{
						Log::Error("루트 시그니처 : 셋 %u (%s) 와 셋 %u (%s) 가 같은 레지스터 %c%u 를 같은 스테이지에 선언함.", a, la->name.c_str(), b, lb->name.c_str(), RegisterClassOf(x.type), x.reg);
						return nullptr;
					}
				}
			}
		}
	}

	auto layoutSet = std::make_shared<D3D12RootLayout>();
	layoutSet->key = key;
	layoutSet->setCount = static_cast<uint8_t>(layoutCount);
	layoutSet->compute = compute;

	std::vector<D3D12_ROOT_PARAMETER> params;
	std::vector<std::vector<D3D12_DESCRIPTOR_RANGE>> ranges;   // 테이블마다 하나. 재할당으로 포인터가 무효화되지 않게 용량을 미리 확보함
	ranges.reserve(static_cast<size_t>(layoutCount) * 2);

	for (uint32_t s = 0; s < layoutCount; ++s)
	{
		const D3D12BindingLayout* layout = m_bindingLayouts.Get(layouts[s]);
		if (layout == nullptr)
		{
			Log::Error("루트 시그니처 : 셋 %u 의 BindingLayoutHandle 이 유효하지 않음.", s);
			return nullptr;
		}
		D3D12RootLayout::SetBinding& sb = layoutSet->sets[s];
		sb.layout = layouts[s];
		for (uint32_t& r : sb.descriptorRoot)
		{
			r = UINT32_MAX;
		}

		std::vector<D3D12_DESCRIPTOR_RANGE> srvRanges, samplerRanges;
		uint8_t srvMask = 0, samplerMask = 0;
		for (uint32_t i = 0; i < layout->desc.slotCount; ++i)
		{
			const BindingSlot& slot = layout->desc.slots[i];
			switch (slot.type)
			{
			case BindingType::ConstantBuffer:
			{
				// 루트 CBV: 드로우마다 GPU 주소를 바인딩함. "CBV 는 루트 디스크립터"로 두는 방식임.
				D3D12_ROOT_PARAMETER p = {};
				p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
				p.Descriptor.ShaderRegister = slot.reg;
				p.Descriptor.RegisterSpace = 0;
				p.ShaderVisibility = visibility(slot.stageMask);
				sb.descriptorRoot[i] = static_cast<uint32_t>(params.size());
				params.push_back(p);
				break;
			}
			case BindingType::BufferResource:
			{
				// 구조체 버퍼: 루트 SRV. Dynamic 버퍼는 링 주소가 프레임마다 바뀌므로
				// 테이블에 넣을 영구 디스크립터를 만들 수 없음 — CBV 와 같이 드로우마다 GPU 주소를 바인딩함.
				D3D12_ROOT_PARAMETER p = {};
				p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
				p.Descriptor.ShaderRegister = slot.reg;
				p.Descriptor.RegisterSpace = 0;
				p.ShaderVisibility = visibility(slot.stageMask);
				sb.descriptorRoot[i] = static_cast<uint32_t>(params.size());
				params.push_back(p);
				break;
			}
			case BindingType::ShaderResource:
			case BindingType::RawBufferResource:
			{
				// raw 버퍼 SRV 는 구조체 버퍼와 달리 테이블에 둠 — raw 는 Default 전용이라 주소가 고정이므로 영구 디스크립터를
				// 만들 수 있고, 디스크립터는 원소 수가 있어 범위 밖 읽기가 0 이 됨 (루트 SRV 는 범위 검사가 없음).
				D3D12_DESCRIPTOR_RANGE r = {};
				r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
				r.NumDescriptors = 1;
				r.BaseShaderRegister = slot.reg;
				r.RegisterSpace = 0;
				r.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;   // 셋의 영구 범위와 같은 순서
				srvRanges.push_back(r);
				srvMask |= slot.stageMask;
				break;
			}
			case BindingType::UnorderedAccess:
			case BindingType::BufferUnorderedAccess:
			case BindingType::RawBufferUnorderedAccess:
			{
				// SRV 와 같은 테이블. CreateResourceSet 이 SRV·UAV 를 슬롯 순서대로 한 범위에 씀.
				// 버퍼 UAV 도 루트 UAV 가 아니라 테이블에 둠 — 루트 UAV 는 범위 검사가 없어 범위 밖 쓰기가 다른 메모리를
				// 덮지만, 디스크립터(원소 수가 있는 뷰)는 범위 밖 쓰기를 버림.
				D3D12_DESCRIPTOR_RANGE r = {};
				r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
				r.NumDescriptors = 1;
				r.BaseShaderRegister = slot.reg;
				r.RegisterSpace = 0;
				r.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
				srvRanges.push_back(r);
				srvMask |= slot.stageMask;
				break;
			}
			case BindingType::Sampler:
			{
				D3D12_DESCRIPTOR_RANGE r = {};
				r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER;
				r.NumDescriptors = 1;
				r.BaseShaderRegister = slot.reg;
				r.RegisterSpace = 0;
				r.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
				samplerRanges.push_back(r);
				samplerMask |= slot.stageMask;
				break;
			}
			}
		}
		if (!srvRanges.empty())
		{
			ranges.push_back(std::move(srvRanges));
			D3D12_ROOT_PARAMETER p = {};
			p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			p.DescriptorTable.NumDescriptorRanges = static_cast<UINT>(ranges.back().size());
			p.DescriptorTable.pDescriptorRanges = ranges.back().data();
			p.ShaderVisibility = visibility(srvMask);
			sb.srvTableRoot = static_cast<uint32_t>(params.size());
			params.push_back(p);
		}
		if (!samplerRanges.empty())
		{
			ranges.push_back(std::move(samplerRanges));
			D3D12_ROOT_PARAMETER p = {};
			p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			p.DescriptorTable.NumDescriptorRanges = static_cast<UINT>(ranges.back().size());
			p.DescriptorTable.pDescriptorRanges = ranges.back().data();
			p.ShaderVisibility = visibility(samplerMask);
			sb.samplerTableRoot = static_cast<uint32_t>(params.size());
			params.push_back(p);
		}
	}

	// 루트 시그니처 예산은 64 DWORD: 루트 디스크립터(CBV·SRV) 2, 디스크립터 테이블 1.
	uint32_t rootCost = 0;
	for (const D3D12_ROOT_PARAMETER& p : params)
	{
		rootCost += (p.ParameterType == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) ? 1 : 2;
	}
	if (rootCost > 64)
	{
		Log::Error("루트 시그니처 : 예산 초과 (%u DWORD > 64). 이 PSO 의 상수버퍼·구조체 버퍼 슬롯 수를 줄일 것.", rootCost);
		return nullptr;
	}

	D3D12_ROOT_SIGNATURE_DESC rsd = {};
	rsd.NumParameters = static_cast<UINT>(params.size());
	rsd.pParameters = params.empty() ? nullptr : params.data();
	rsd.NumStaticSamplers = 0;
	rsd.pStaticSamplers = nullptr;
	rsd.Flags = compute ? D3D12_ROOT_SIGNATURE_FLAG_NONE : D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

	ComPtr<ID3DBlob> blob, error;
	HRESULT hr = D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, blob.GetAddressOf(), error.GetAddressOf());
	if (FAILED(hr))
	{
		Log::Error("D3D12SerializeRootSignature 실패: %s", error ? static_cast<const char*>(error->GetBufferPointer()) : Log::HrToString(hr).c_str());
		return nullptr;
	}
	hr = m_device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(layoutSet->rootSignature.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateRootSignature 실패. %s", Log::HrToString(hr).c_str());
		return nullptr;
	}
	SetDebugName(layoutSet->rootSignature.Get(), compute ? "ComputeRootSignature" : "RootSignature");
	Log::Info("루트 시그니처 생성%s: 셋 %u개, 루트 파라미터 %u개, %u / 64 DWORD (루트 디스크립터 + SRV·UAV/샘플러 테이블)", compute ? " (컴퓨트)" : "", layoutCount, rsd.NumParameters, rootCost);
	m_rootLayouts[key] = layoutSet;
	return layoutSet;
}

// ------------------------------------------------------------------ 바인딩 레이아웃 / 리소스 셋

BindingLayoutHandle D3D12Device::CreateBindingLayout(const BindingLayoutDesc& descIn)
{
	const char* name = descIn.debugName ? descIn.debugName : "";
	if (descIn.slotCount > kMaxBindingSlots)
	{
		Log::Error("CreateBindingLayout : 슬롯이 너무 많음 (%s, %u > %u).", name, descIn.slotCount, kMaxBindingSlots);
		return BindingLayoutHandle{};
	}
	for (uint32_t i = 0; i < descIn.slotCount; ++i)
	{
		const BindingSlot& slot = descIn.slots[i];
		if (slot.stageMask == 0)
		{
			Log::Error("CreateBindingLayout : 슬롯 %u 의 stageMask가 0 (%s).", i, name);
			return BindingLayoutHandle{};
		}
		// D3D11 백엔드와 같은 규칙: 컴퓨트 슬롯은 단독, UAV 는 컴퓨트 전용.
		if (((slot.stageMask & ShaderStageMask_Compute) && slot.stageMask != ShaderStageMask_Compute) ||
			(IsUavBinding(slot.type) && slot.stageMask != ShaderStageMask_Compute))
		{
			Log::Error("CreateBindingLayout : 슬롯 %u 의 stageMask 가 잘못됨 — 컴퓨트는 단독, UAV 는 컴퓨트 전용 (%s).", i, name);
			return BindingLayoutHandle{};
		}
		uint8_t limit = 0;
		switch (slot.type)
		{
		case BindingType::ConstantBuffer:           limit = kMaxCbvRegister; break;
		case BindingType::ShaderResource:           limit = kMaxSrvRegister; break;
		case BindingType::BufferResource:           limit = kMaxSrvRegister; break;   // 텍스처와 같은 t# 공간
		case BindingType::RawBufferResource:        limit = kMaxSrvRegister; break;
		case BindingType::Sampler:                  limit = kMaxSamplerRegister; break;
		case BindingType::UnorderedAccess:          limit = kMaxUavRegister; break;
		case BindingType::BufferUnorderedAccess:    limit = kMaxUavRegister; break;   // 텍스처 UAV 와 같은 u# 공간
		case BindingType::RawBufferUnorderedAccess: limit = kMaxUavRegister; break;
		}
		if (slot.reg >= limit)
		{
			Log::Error("CreateBindingLayout : 슬롯 %u 레지스터 %u 가 상한 %u 이상 (%s).", i, slot.reg, limit, name);
			return BindingLayoutHandle{};
		}
		for (uint32_t j = 0; j < i; ++j)
		{
			const BindingSlot& other = descIn.slots[j];
			if (RegisterClassOf(other.type) == RegisterClassOf(slot.type) && other.reg == slot.reg && (other.stageMask & slot.stageMask) != 0)
			{
				Log::Error("CreateBindingLayout : 슬롯 %u 와 %u 가 같은 레지스터를 같은 스테이지에 선언 (%s).", j, i, name);
				return BindingLayoutHandle{};
			}
		}
	}
	D3D12BindingLayout layout;
	layout.desc = descIn;
	layout.desc.debugName = nullptr;
	layout.name = name;
	return m_bindingLayouts.Add(std::move(layout));
}

void D3D12Device::DestroyBindingLayout(BindingLayoutHandle handle)
{
	m_bindingLayouts.Remove(handle);
}

ResourceSetHandle D3D12Device::CreateResourceSet(const ResourceSetDesc& descIn)
{
	const char* name = descIn.debugName ? descIn.debugName : "";
	const D3D12BindingLayout* layout = m_bindingLayouts.Get(descIn.layout);
	if (layout == nullptr)
	{
		Log::Error("CreateResourceSet : 유효하지 않은 BindingLayoutHandle (%s).", name);
		return ResourceSetHandle{};
	}

	// 검증 + 테이블 크기 계산
	uint32_t srvCount = 0, samplerCount = 0;
	for (uint32_t i = 0; i < layout->desc.slotCount; ++i)
	{
		const BindingSlot& slot = layout->desc.slots[i];
		const ResourceBinding& binding = descIn.bindings[i];
		switch (slot.type)
		{
		case BindingType::ConstantBuffer:
		{
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			if (buffer == nullptr || !(buffer->desc.bindFlags & BufferBind_Constant))
			{
				Log::Error("CreateResourceSet : 슬롯 %u (b%u) 에 상수버퍼가 아닌 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			break;
		}
		case BindingType::BufferResource:
		{
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			if (buffer == nullptr || !(buffer->desc.bindFlags & BufferBind_ShaderResource) || buffer->desc.stride == 0)
			{
				Log::Error("CreateResourceSet : 슬롯 %u (t%u) 에 구조체 버퍼(BufferBind_ShaderResource, stride > 0)가 아닌 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			break;
		}
		case BindingType::ShaderResource:
		{
			const D3D12Texture* texture = m_textures.Get(binding.texture);
			if (texture == nullptr || !(texture->desc.bindFlags & TextureBind_ShaderResource))
			{
				Log::Error("CreateResourceSet : 슬롯 %u (t%u) 에 SRV 가능한 텍스처가 아닌 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			++srvCount;
			break;
		}
		case BindingType::Sampler:
			if (m_samplers.Get(binding.sampler) == nullptr)
			{
				Log::Error("CreateResourceSet : 슬롯 %u (s%u) 에 유효하지 않은 샘플러 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			++samplerCount;
			break;
		case BindingType::UnorderedAccess:
		{
			// UAV 디스크립터는 SRV 와 같은 테이블(셰이더 가시 CBV/SRV/UAV 힙)에 슬롯 순서대로 들어감.
			const D3D12Texture* texture = m_textures.Get(binding.texture);
			if (texture == nullptr || !(texture->desc.bindFlags & TextureBind_UnorderedAccess) || binding.mip >= texture->desc.mipLevels)
			{
				Log::Error("CreateResourceSet : 슬롯 %u (u%u) 에 UAV 가능한 텍스처가 아니거나 밉 %u 이 범위 밖 (%s).", i, slot.reg, binding.mip, name);
				return ResourceSetHandle{};
			}
			++srvCount;
			break;
		}
		case BindingType::BufferUnorderedAccess:
		{
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			if (buffer == nullptr || !(buffer->desc.bindFlags & BufferBind_UnorderedAccess) || buffer->desc.stride == 0 || !buffer->resource)
			{
				Log::Error("CreateResourceSet : 슬롯 %u (u%u) 에 구조체 UAV 버퍼(BufferBind_UnorderedAccess, stride > 0)가 아닌 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			++srvCount;
			break;
		}
		case BindingType::RawBufferResource:
		{
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			constexpr uint8_t kNeed = BufferBind_Raw | BufferBind_ShaderResource;
			if (buffer == nullptr || (buffer->desc.bindFlags & kNeed) != kNeed || !buffer->resource)
			{
				Log::Error("CreateResourceSet : 슬롯 %u (t%u) 에 raw SRV 버퍼(BufferBind_Raw | BufferBind_ShaderResource)가 아닌 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			++srvCount;   // 테이블에 들어감 (구조체 버퍼의 루트 SRV 와 다름)
			break;
		}
		case BindingType::RawBufferUnorderedAccess:
		{
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			constexpr uint8_t kNeed = BufferBind_Raw | BufferBind_UnorderedAccess;
			if (buffer == nullptr || (buffer->desc.bindFlags & kNeed) != kNeed || !buffer->resource)
			{
				Log::Error("CreateResourceSet : 슬롯 %u (u%u) 에 raw UAV 버퍼(BufferBind_Raw | BufferBind_UnorderedAccess)가 아닌 핸들 (%s).", i, slot.reg, name);
				return ResourceSetHandle{};
			}
			++srvCount;
			break;
		}
		}
	}

	// 디스크립터 테이블: 셰이더 가시 힙의 영구 범위. 슬롯 순서 = 루트 시그니처 range 순서 (SRV·UAV 가 섞여 한 범위).
	D3D12ResourceSet set;
	set.desc = descIn;
	set.desc.debugName = nullptr;
	set.name = name;
	set.srvCount = srvCount;
	set.samplerCount = samplerCount;
	if (srvCount > 0)
	{
		set.srvTableStart = m_srvHeap.Allocate(srvCount);
		if (set.srvTableStart == D3D12DescriptorHeap::kInvalid)
		{
			Log::Error("CreateResourceSet : SRV 힙 부족 (%s).", name);
			return ResourceSetHandle{};
		}
	}
	if (samplerCount > 0)
	{
		set.samplerTableStart = m_samplerHeap.Allocate(samplerCount);
		if (set.samplerTableStart == D3D12DescriptorHeap::kInvalid)
		{
			Log::Error("CreateResourceSet : 샘플러 힙 부족 (%s).", name);
			m_srvHeap.Free(set.srvTableStart, srvCount);
			return ResourceSetHandle{};
		}
	}
	uint32_t srvOffset = 0, samplerOffset = 0;
	for (uint32_t i = 0; i < layout->desc.slotCount; ++i)
	{
		const BindingSlot& slot = layout->desc.slots[i];
		const ResourceBinding& binding = descIn.bindings[i];
		if (slot.type == BindingType::ShaderResource)
		{
			D3D12Texture* texture = m_textures.Get(binding.texture);
			m_device->CopyDescriptorsSimple(1, m_srvHeap.Cpu(set.srvTableStart + srvOffset++), GetSRV(*texture), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		}
		else if (slot.type == BindingType::UnorderedAccess)
		{
			// UAV 는 스테이징 사본 없이 셰이더 가시 힙에 바로 만듦 (CPU 가 읽을 일이 없으므로 복사 원본이 필요 없음).
			// 포맷은 typed 포맷 그대로 (sRGB·깊이는 CreateTexture 가 이미 거부함). 밉 하나만 봄.
			// 큐브·큐브 배열은 그 밉의 모든 면을 가리키는 2D 배열 뷰 (RWTexture2DArray).
			D3D12Texture* texture = m_textures.Get(binding.texture);
			D3D12_UNORDERED_ACCESS_VIEW_DESC vd = {};
			vd.Format = D3D12Convert::ToDXGI(texture->desc.format);
			if (IsCubeDimension(texture->desc.dimension))
			{
				vd.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
				vd.Texture2DArray.MipSlice = binding.mip;
				vd.Texture2DArray.FirstArraySlice = 0;
				vd.Texture2DArray.ArraySize = GetArraySize(texture->desc);
				vd.Texture2DArray.PlaneSlice = 0;
			}
			else
			{
				vd.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
				vd.Texture2D.MipSlice = binding.mip;
				vd.Texture2D.PlaneSlice = 0;
			}
			m_device->CreateUnorderedAccessView(texture->resource.Get(), nullptr, &vd, m_srvHeap.Cpu(set.srvTableStart + srvOffset++));
		}
		else if (slot.type == BindingType::BufferUnorderedAccess)
		{
			// RWStructuredBuffer 뷰. 원소 수 = size / stride (범위 밖 쓰기는 버려짐). 카운터 없음.
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			D3D12_UNORDERED_ACCESS_VIEW_DESC vd = {};
			vd.Format = DXGI_FORMAT_UNKNOWN;
			vd.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			vd.Buffer.FirstElement = 0;
			vd.Buffer.NumElements = buffer->desc.size / buffer->desc.stride;
			vd.Buffer.StructureByteStride = buffer->desc.stride;
			vd.Buffer.CounterOffsetInBytes = 0;
			vd.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_NONE;
			m_device->CreateUnorderedAccessView(buffer->resource.Get(), nullptr, &vd, m_srvHeap.Cpu(set.srvTableStart + srvOffset++));
		}
		else if (slot.type == BindingType::RawBufferResource)
		{
			// ByteAddressBuffer 뷰: R32_TYPELESS + RAW, 원소 = 4바이트 단위. UAV 와 같이 셰이더 가시 힙에 바로 만듦.
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			D3D12_SHADER_RESOURCE_VIEW_DESC vd = {};
			vd.Format = DXGI_FORMAT_R32_TYPELESS;
			vd.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			vd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			vd.Buffer.FirstElement = 0;
			vd.Buffer.NumElements = buffer->desc.size / 4;
			vd.Buffer.StructureByteStride = 0;
			vd.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
			m_device->CreateShaderResourceView(buffer->resource.Get(), &vd, m_srvHeap.Cpu(set.srvTableStart + srvOffset++));
		}
		else if (slot.type == BindingType::RawBufferUnorderedAccess)
		{
			// RWByteAddressBuffer 뷰: R32_TYPELESS + RAW. 카운터 없음.
			const D3D12Buffer* buffer = m_buffers.Get(binding.buffer);
			D3D12_UNORDERED_ACCESS_VIEW_DESC vd = {};
			vd.Format = DXGI_FORMAT_R32_TYPELESS;
			vd.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
			vd.Buffer.FirstElement = 0;
			vd.Buffer.NumElements = buffer->desc.size / 4;
			vd.Buffer.StructureByteStride = 0;
			vd.Buffer.CounterOffsetInBytes = 0;
			vd.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
			m_device->CreateUnorderedAccessView(buffer->resource.Get(), nullptr, &vd, m_srvHeap.Cpu(set.srvTableStart + srvOffset++));
		}
		else if (slot.type == BindingType::Sampler)
		{
			const D3D12Sampler* sampler = m_samplers.Get(binding.sampler);
			m_device->CopyDescriptorsSimple(1, m_samplerHeap.Cpu(set.samplerTableStart + samplerOffset++), m_samplerStaging.Cpu(sampler->staging), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);
		}
	}
	return m_resourceSets.Add(std::move(set));
}

void D3D12Device::DestroyResourceSet(ResourceSetHandle handle)
{
	D3D12ResourceSet* set = m_resourceSets.Get(handle);
	if (set == nullptr) return;
	// 이전 프레임의 드로우가 이 테이블을 아직 읽고 있을 수 있음.
	DeferFree(&m_srvHeap, set->srvTableStart, set->srvCount);
	DeferFree(&m_samplerHeap, set->samplerTableStart, set->samplerCount);
	m_resourceSets.Remove(handle);
}

// ------------------------------------------------------------------ ImGui 어댑터 (imgui_impl_dx12)

void D3D12Device::ImGuiSrvAlloc(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu)
{
	D3D12Device* self = static_cast<D3D12Device*>(info->UserData);
	const uint32_t index = self->m_srvHeap.Allocate(1);
	*outCpu = self->m_srvHeap.Cpu(index);
	*outGpu = self->m_srvHeap.Gpu(index);
}

void D3D12Device::ImGuiSrvFree(ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE gpu)
{
	(void)cpu;
	D3D12Device* self = static_cast<D3D12Device*>(info->UserData);
	const uint32_t index = static_cast<uint32_t>((gpu.ptr - self->m_srvHeap.Gpu(0).ptr) / self->m_srvHeap.GetIncrement());
	self->DeferFree(&self->m_srvHeap, index, 1);
}

bool D3D12Device::InitImGui()
{
	// imgui_impl_dx12 는 셰이더 가시 SRV 힙 하나와 그 안의 슬롯 할당기를 요구함. 엔진의 힙을 그대로 넘김 —
	// 그래야 프레임에 힙이 하나만 바인딩되고, ImGui 가 SetDescriptorHeaps 를 호출해도 상태가 바뀌지 않음.
	ImGui_ImplDX12_InitInfo info = {};
	info.Device = m_device.Get();
	info.CommandQueue = m_queue.Get();
	info.NumFramesInFlight = kFrameCount;
	info.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;   // UI 패스는 UNORM 뷰
	info.DSVFormat = DXGI_FORMAT_UNKNOWN;
	info.UserData = this;
	info.SrvDescriptorHeap = m_srvHeap.Get();
	info.SrvDescriptorAllocFn = &D3D12Device::ImGuiSrvAlloc;
	info.SrvDescriptorFreeFn = &D3D12Device::ImGuiSrvFree;
	if (!ImGui_ImplDX12_Init(&info))
	{
		Log::Error("ImGui DX12 백엔드 초기화 실패");
		return false;
	}
	m_imguiInitialized = true;
	return true;
}

void D3D12Device::NewFrameImGui()
{
	if (m_imguiInitialized)
	{
		ImGui_ImplDX12_NewFrame();
	}
}

void D3D12Device::RenderImGui()
{
	if (m_imguiInitialized && m_list)
	{
		ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), m_list.Get());
	}
}

void D3D12Device::ShutdownImGui()
{
	if (!m_imguiInitialized) return;
	// imgui_impl_dx12 는 폰트 텍스처·프레임별 정점 버퍼·PSO 를 바로 Release 함.
	// Engine::Shutdown 은 장치를 놓기(ReleaseDevice 의 WaitForGpu) 전에 이것을 부름.
	// 따라서 여기서 먼저 GPU 를 기다리지 않으면 무거운 프레임 뒤에 "쓰는 중인 객체 삭제" 오류가 남
	// (디버그 레이어가 예외 0x87D 로 프로세스를 끝냄).
	WaitForGpu();
	ImGui_ImplDX12_Shutdown();
	m_imguiInitialized = false;
}

uint64_t D3D12Device::GetImGuiTextureId(TextureHandle handle)
{
	D3D12Texture* texture = m_textures.Get(handle);
	if (texture == nullptr || !texture->resource) return 0;
	if (texture->srvVisible == D3D12DescriptorHeap::kInvalid)
	{
		texture->srvVisible = m_srvHeap.Allocate(1);
		m_device->CopyDescriptorsSimple(1, m_srvHeap.Cpu(texture->srvVisible), GetSRV(*texture), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	}
	// imgui_impl_dx12 의 ImTextureID 는 셰이더 가시 힙의 GPU 핸들 값임.
	return m_srvHeap.Gpu(texture->srvVisible).ptr;
}

// ------------------------------------------------------------------ 타임스탬프

bool D3D12Device::CreateTimestampResources()
{
	D3D12_QUERY_HEAP_DESC heapDesc = {};
	heapDesc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
	heapDesc.Count = kFrameCount * kMaxTimestamps;
	HRESULT hr = m_device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(m_timestampHeap.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("CreateQueryHeap(TIMESTAMP) 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}
	SetDebugName(m_timestampHeap.Get(), "TimestampHeap");

	const D3D12_HEAP_PROPERTIES heap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_READBACK);
	const D3D12_RESOURCE_DESC desc = D3D12Convert::BufferDesc(static_cast<UINT64>(kFrameCount) * kMaxTimestamps * sizeof(uint64_t));
	hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_timestampReadback.GetAddressOf()));
	if (FAILED(hr))
	{
		Log::Error("타임스탬프 리드백 버퍼 생성 실패. %s", Log::HrToString(hr).c_str());
		return false;
	}
	SetDebugName(m_timestampReadback.Get(), "TimestampReadback");
	for (uint32_t i = 0; i < kFrameCount; ++i)
	{
		m_timestampWritten[i] = 0;
	}
	return true;
}

void D3D12Device::CreatePipelineStatsResources()
{
	D3D12_QUERY_HEAP_DESC heapDesc = {};
	heapDesc.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS;
	heapDesc.Count = kFrameCount * kMaxPipelineStats;
	HRESULT hr = m_device->CreateQueryHeap(&heapDesc, IID_PPV_ARGS(m_statsHeap.GetAddressOf()));
	if (SUCCEEDED(hr))
	{
		const D3D12_HEAP_PROPERTIES heap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_READBACK);
		const D3D12_RESOURCE_DESC desc = D3D12Convert::BufferDesc(static_cast<UINT64>(heapDesc.Count) * sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS));
		hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_statsReadback.GetAddressOf()));
	}
	if (FAILED(hr))
	{
		Log::Warn("파이프라인 통계 쿼리를 만들지 못함. 통계 없이 계속함. %s", Log::HrToString(hr).c_str());
		m_statsHeap.Reset();
		m_statsReadback.Reset();
		return;
	}
	SetDebugName(m_statsHeap.Get(), "PipelineStatsHeap");
	SetDebugName(m_statsReadback.Get(), "PipelineStatsReadback");
}

void D3D12Device::BeginPipelineStats(uint32_t slot)
{
	if (slot >= kMaxPipelineStats || !m_statsHeap || !m_list || m_statsBegun[m_frameIndex][slot]) return;
	m_list->BeginQuery(m_statsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, m_frameIndex * kMaxPipelineStats + slot);
	m_statsBegun[m_frameIndex][slot] = true;
}

void D3D12Device::EndPipelineStats(uint32_t slot)
{
	if (slot >= kMaxPipelineStats || !m_statsHeap || !m_list || !m_statsBegun[m_frameIndex][slot] || m_statsWritten[m_frameIndex][slot]) return;
	m_list->EndQuery(m_statsHeap.Get(), D3D12_QUERY_TYPE_PIPELINE_STATISTICS, m_frameIndex * kMaxPipelineStats + slot);
	m_statsWritten[m_frameIndex][slot] = true;
}

void D3D12Device::ReadPipelineStats(uint32_t slot)
{
	// ReadTimestamps 와 같이 이 슬롯의 펜스를 기다린 뒤에 부름.
	bool any = false;
	for (const bool written : m_statsWritten[slot]) any = any || written;
	for (RHI::PipelineStatsResult& result : m_lastPipelineStats) result = RHI::PipelineStatsResult{};
	if (any && m_statsReadback)
	{
		constexpr SIZE_T kStride = sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
		const D3D12_RANGE readRange = { slot * kMaxPipelineStats * kStride, (slot + 1) * kMaxPipelineStats * kStride };
		void* mapped = nullptr;
		if (SUCCEEDED(m_statsReadback->Map(0, &readRange, &mapped)) && mapped != nullptr)
		{
			const auto* values = reinterpret_cast<const D3D12_QUERY_DATA_PIPELINE_STATISTICS*>(static_cast<const uint8_t*>(mapped) + readRange.Begin);
			for (uint32_t i = 0; i < kMaxPipelineStats; ++i)
			{
				if (!m_statsWritten[slot][i]) continue;
				m_lastPipelineStats[i] = { .valid = true, .inputTriangles = values[i].IAPrimitives, .rasterTriangles = values[i].CPrimitives, .vsInvocations = values[i].VSInvocations, .psInvocations = values[i].PSInvocations };
			}
			const D3D12_RANGE noWrite = { 0, 0 };
			m_statsReadback->Unmap(0, &noWrite);
			m_hasPipelineStats = true;
		}
	}
	for (uint32_t i = 0; i < kMaxPipelineStats; ++i)
	{
		m_statsBegun[slot][i] = false;
		m_statsWritten[slot][i] = false;
	}
}

bool D3D12Device::GetPipelineStatsResults(std::span<RHI::PipelineStatsResult> results)
{
	if (!m_hasPipelineStats) return false;
	for (size_t i = 0; i < results.size(); ++i)
	{
		results[i] = i < kMaxPipelineStats ? m_lastPipelineStats[i] : RHI::PipelineStatsResult{};
	}
	return true;
}

void D3D12Device::ListRenderTextures(std::vector<RHI::RenderTextureInfo>& out) const
{
	out.clear();
	m_textures.ForEach([&](const D3D12Texture& texture)
	{
		if ((texture.desc.bindFlags & (TextureBind_RenderTarget | TextureBind_DepthStencil | TextureBind_UnorderedAccess)) == 0) return;
		RHI::RenderTextureInfo info;
		info.name = texture.name;
		info.desc = texture.desc;
		info.desc.debugName = nullptr;
		info.bytes = GetTextureBytes(texture.desc);
		out.push_back(std::move(info));
	});
}

bool D3D12Device::QueryVideoMemory(RHI::VideoMemoryInfo& info) const
{
	if (!m_adapter3) return false;
	DXGI_QUERY_VIDEO_MEMORY_INFO local = {}, nonLocal = {};
	if (FAILED(m_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local))) return false;
	if (FAILED(m_adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocal))) return false;
	info.localUsage = local.CurrentUsage;
	info.localBudget = local.Budget;
	info.nonLocalUsage = nonLocal.CurrentUsage;
	return true;
}

void D3D12Device::WriteTimestamp(uint32_t slot)
{
	if (slot >= kMaxTimestamps || !m_timestampHeap || !m_list) return;
	m_list->EndQuery(m_timestampHeap.Get(), D3D12_QUERY_TYPE_TIMESTAMP, m_frameIndex * kMaxTimestamps + slot);
	if (slot + 1 > m_timestampWritten[m_frameIndex])
	{
		m_timestampWritten[m_frameIndex] = slot + 1;
	}
}

void D3D12Device::ReadTimestamps(uint32_t slot)
{
	// BeginFrame 이 이 슬롯의 펜스를 기다린 직후에 호출함.
	// 리드백 버퍼는 READBACK 힙에 있으므로 Map 하면 바로 읽을 수 있음.
	const uint32_t written = m_timestampWritten[slot];
	if (!m_timestampReadback || written == 0)
	{
		m_timestampWritten[slot] = 0;
		return;
	}
	const D3D12_RANGE readRange = { static_cast<SIZE_T>(slot) * kMaxTimestamps * sizeof(uint64_t),
									static_cast<SIZE_T>(slot) * kMaxTimestamps * sizeof(uint64_t) + written * sizeof(uint64_t) };
	void* mapped = nullptr;
	if (SUCCEEDED(m_timestampReadback->Map(0, &readRange, &mapped)) && mapped != nullptr)
	{
		const uint64_t* values = reinterpret_cast<const uint64_t*>(static_cast<const uint8_t*>(mapped) + readRange.Begin);
		for (uint32_t i = 0; i < kMaxTimestamps; ++i)
		{
			m_lastTicks[i] = i < written ? values[i] : 0;
		}
		const D3D12_RANGE noWrite = { 0, 0 };
		m_timestampReadback->Unmap(0, &noWrite);
		if (m_lastFrequency == 0)
		{
			m_queue->GetTimestampFrequency(&m_lastFrequency);
		}
		m_lastFrameNumber = m_timestampFrame[slot];
		m_hasTimestampResults = m_lastFrequency != 0;
	}
	m_timestampWritten[slot] = 0;
}

bool D3D12Device::GetTimestampResults(std::span<uint64_t> ticks, uint64_t& frequency, uint64_t& frameNumber)
{
	if (!m_hasTimestampResults) return false;
	const size_t n = ticks.size() < kMaxTimestamps ? ticks.size() : kMaxTimestamps;
	for (size_t i = 0; i < n; ++i)
	{
		ticks[i] = m_lastTicks[i];
	}
	frequency = m_lastFrequency;
	frameNumber = m_lastFrameNumber;
	return true;
}

// ------------------------------------------------------------------ 백버퍼 리드백 (스크린샷)

void D3D12Device::RecordBackBufferReadback()
{
	m_readbackRequested = false;
	D3D12Texture* texture = m_textures.Get(m_backBuffers[m_backBufferIndex]);
	if (texture == nullptr || !texture->resource) return;

	const D3D12_RESOURCE_DESC desc = texture->resource->GetDesc();
	UINT64 total = 0;
	m_device->GetCopyableFootprints(&desc, 0, 1, 0, &m_readbackFootprint, nullptr, nullptr, &total);
	if (!m_readbackBuffer || m_readbackBuffer->GetDesc().Width < total)
	{
		m_readbackBuffer.Reset();
		const D3D12_HEAP_PROPERTIES heap = D3D12Convert::HeapProperties(D3D12_HEAP_TYPE_READBACK);
		const D3D12_RESOURCE_DESC rd = D3D12Convert::BufferDesc(total);
		const HRESULT hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(m_readbackBuffer.GetAddressOf()));
		if (FAILED(hr))
		{
			Log::Error("리드백 버퍼 생성 실패. %s", Log::HrToString(hr).c_str());
			return;
		}
		SetDebugName(m_readbackBuffer.Get(), "BackBufferReadback");
	}

	// 백버퍼는 UI 패스 뒤 PRESENT 상태임 (Renderer::EndUIPass). COPY_SOURCE 로 전이했다가 다시 되돌림.
	D3D12_RESOURCE_BARRIER toCopy = D3D12Convert::TransitionBarrier(texture->resource.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
	m_list->ResourceBarrier(1, &toCopy);
	D3D12_TEXTURE_COPY_LOCATION dst = {};
	dst.pResource = m_readbackBuffer.Get();
	dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	dst.PlacedFootprint = m_readbackFootprint;
	D3D12_TEXTURE_COPY_LOCATION src = {};
	src.pResource = texture->resource.Get();
	src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	src.SubresourceIndex = 0;
	m_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
	D3D12_RESOURCE_BARRIER toPresent = D3D12Convert::TransitionBarrier(texture->resource.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
	m_list->ResourceBarrier(1, &toPresent);
	m_readbackWidth = static_cast<uint32_t>(desc.Width);
	m_readbackHeight = desc.Height;
	m_readbackPending = true;
}

void D3D12Device::FinishBackBufferReadback()
{
	m_readbackPending = false;
	WaitForGpu();
	void* mapped = nullptr;
	// 마지막 행에는 RowPitch 여백이 없음 (GetCopyableFootprints 의 전체 크기). RowPitch × 높이로 잡으면 너비가 64 의 배수가 아닐 때
	// 버퍼 크기를 넘어 Map 이 실패함.
	const D3D12_RANGE range = { 0, static_cast<SIZE_T>(m_readbackFootprint.Footprint.RowPitch) * (m_readbackHeight - 1) + static_cast<SIZE_T>(m_readbackWidth) * 4 };
	const HRESULT hr = m_readbackBuffer->Map(0, &range, &mapped);
	if (FAILED(hr) || mapped == nullptr)
	{
		Log::Error("백버퍼 리드백 Map 실패. %s", Log::HrToString(hr).c_str());
		return;
	}
	m_readbackPixels.resize(static_cast<size_t>(m_readbackWidth) * m_readbackHeight * 4);
	for (uint32_t y = 0; y < m_readbackHeight; ++y)
	{
		std::memcpy(m_readbackPixels.data() + static_cast<size_t>(y) * m_readbackWidth * 4, static_cast<const uint8_t*>(mapped) + static_cast<size_t>(y) * m_readbackFootprint.Footprint.RowPitch, static_cast<size_t>(m_readbackWidth) * 4);
	}
	const D3D12_RANGE noWrite = { 0, 0 };
	m_readbackBuffer->Unmap(0, &noWrite);
	m_readbackReady = true;
}

bool D3D12Device::TakeReadbackResult(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height)
{
	if (!m_readbackReady) return false;
	rgba.swap(m_readbackPixels);
	width = m_readbackWidth;
	height = m_readbackHeight;
	m_readbackPixels.clear();
	m_readbackReady = false;
	return true;
}

bool D3D12Device::ReadStagingBuffer(BufferHandle handle, void* out, uint32_t size)
{
	const D3D12Buffer* buffer = GetBuffer(handle);
	if (buffer == nullptr || !buffer->resource || out == nullptr || buffer->desc.usage != BufferUsage::Staging || size > buffer->desc.size)
	{
		Log::Error("ReadStagingBuffer : Staging 버퍼가 아니거나 크기가 큼.");
		return false;
	}
	// 리드백 힙. 복사를 기록한 프레임의 펜스는 BeginFrame 이 이미 기다렸음 (호출자 규칙 — Device.h).
	// 읽은 범위만 알리고 쓴 범위는 비움 (CPU 가 쓰지 않음).
	const D3D12_RANGE readRange{ 0, size };
	void* mapped = nullptr;
	const HRESULT hr = buffer->resource->Map(0, &readRange, &mapped);
	if (FAILED(hr) || mapped == nullptr)
	{
		Log::Error("ReadStagingBuffer : Map 실패 (%s). %s", buffer->name.c_str(), Log::HrToString(hr).c_str());
		return false;
	}
	std::memcpy(out, mapped, size);
	const D3D12_RANGE noWrite{ 0, 0 };
	buffer->resource->Unmap(0, &noWrite);
	return true;
}
