#pragma once

// 여기에는 "거의 모든 파일이 쓰는 것"만 둠.
// 특정 기능에만 필요한 헤더는 그것을 쓰는 .cpp에서 직접 include할 것.
//
// Direct3D 헤더(d3d11 / d3d12 / dxgi / d3dcompiler)는 여기에 두지 않음.
// 이 헤더들을 include하는 곳:
//   RHI/D3D11/D3D11Common.h       (d3d11, dxgi, d3dcompiler)
//   RHI/D3D12/D3D12Common.h       (d3d12, dxgi)
//   RHI/DXBC/ShaderCompiler.cpp   (d3dcompiler, d3d11shader)
//   Graphics/TextureImporter.cpp  (d3d11) — 아래 예외
// D3D11Common.h 를 include하는 것은 같은 폴더 안의 파일뿐임.
// RHI 폴더 밖에서 D3D 타입이 필요해지면 그곳이 곧 추상화가 새는 지점임.
//
// 예외: TextureImporter.cpp.
//   텍스처를 BC7 로 변환할 때 DirectXTex 의 GPU 인코더가 ID3D11Device 를 받아서, 임시 D3D11 장치를 직접 만듦.
//   렌더러의 장치와 별개이고 D3D 타입이 이 .cpp 밖으로 나가지 않으므로 새는 지점으로 보지 않음.

// 기본
#include <windows.h>

#include <DirectXMath.h>   // XNA 수학 라이브러리
// using namespace DirectX 는 두지 않음.
// 헤더에서는 DirectX:: 를 붙이고, .cpp에서만 파일 지역 using을 씀.

// 표준 라이브러리
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
