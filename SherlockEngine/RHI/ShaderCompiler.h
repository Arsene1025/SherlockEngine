#pragma once
#include <cstdint>
#include <span>   // C++20: 바이트코드 읽기 전용 인자
#include <string>
#include <vector>
#include "RHI/BindingTypes.h"
#include "RHI/PipelineTypes.h"   // ShaderStage

// HLSL → 바이트코드. Device는 바이트코드만 받음 (RHI는 컴파일러를 모름).
//
// 빌드 때 fxc로 만든 .cso를 우선 쓰고, Debug 빌드에서 소스 .hlsl이
// .cso보다 새로우면 런타임 컴파일로 대체함. 핫리로드는 Renderer가 원본 파일의
// 수정 시각을 감시하다가 CompileFromFile을 다시 부르는 방식으로 구현함.
namespace ShaderCompiler
{
	// D3DCompileFromFile. Debug 빌드는 D3DCOMPILE_DEBUG | SKIP_OPTIMIZATION,
	// 그 외는 OPTIMIZATION_LEVEL3. 컴파일러 메시지(줄 번호 포함)를 Log로 보냄.
	// path가 절대 경로여야 셰이더 안의 #include가 그 파일 위치를 기준으로 풀림.
	// 타깃 프로파일("vs_5_0" 등)은 stage를 보고 구현부가 정함. 호출자는 셰이더 모델을 모름.
	bool CompileFromFile(const std::wstring& path, const char* entryPoint, ShaderStage stage, std::vector<uint8_t>& outBytecode);

	// 파일을 통째로 읽음(.cso 로드용).
	bool LoadFile(const std::wstring& path, std::vector<uint8_t>& outBytes);

	// .cso 우선, 필요하면 런타임 컴파일.
	//   Debug : 소스 .hlsl 또는 그것이 include 하는 헤더 중 하나라도 .cso보다 새로우면 소스를 컴파일함.
	//   Release: .cso를 로드함. 없으면 경고를 남기고 exe 옆 .hlsl을 컴파일함.
	// hlslName에는 "BasicVertexShader.hlsl" 처럼 파일 이름만 넘김. outSource에는 실제로 사용한 경로가 담김.
	bool LoadOrCompile(const wchar_t* hlslName, const char* entryPoint, ShaderStage stage, std::vector<uint8_t>& outBytecode, std::wstring* outSource = nullptr);

	// 리플렉션으로 cbuffer 크기를 C++ 구조체 크기와 대조함. 패킹이 어긋나면
	// 화면이 조용히 깨지는 대신 여기서 잡힘. 셰이더가 그 cbuffer를 쓰지 않아
	// 리플렉션에 없으면 true(검사할 것이 없음)를 돌려주고 Info 로그를 남김.
	// C++20: 읽기만 하는 바이트코드 인자는 const std::vector<uint8_t>& 대신 std::span<const uint8_t> 로 받음.
	// vector 뿐 아니라 C 배열·ShaderDesc::bytecode 도 그대로 들어옴.
	bool ValidateConstantBufferSize(std::span<const uint8_t> bytecode, const char* cbufferName, uint32_t expectedSize);

	// 셰이더가 선언한 cbuffer 를 전부 읽음 (이름·크기·변수 수). 호출자가 "어떤 셰이더에 어떤 cbuffer 가
	// 있는지"를 손으로 적지 않고, 나온 것을 전부 C++ 구조체 표와 대조할 수 있음. 리플렉션 실패면 false.
	struct ReflectedConstantBuffer
	{
		std::string name;
		uint32_t size = 0;
		uint32_t variables = 0;
	};
	bool ReflectConstantBuffers(std::span<const uint8_t> bytecode, std::vector<ReflectedConstantBuffer>& out);

	// 셰이더가 실제로 쓰는 바인딩(b#/t#/s#/u#)을 리플렉션으로 읽음.
	//   StructuredBuffer    → BufferResource (t#)
	//   RWTexture2D         → UnorderedAccess (u#)
	//   RWStructuredBuffer  → BufferUnorderedAccess (u#)
	//   ByteAddressBuffer   → RawBufferResource (t#)
	//   RWByteAddressBuffer → RawBufferUnorderedAccess (u#)
	// Renderer가 직접 선언한 BindingLayout과 대조하는 데 씀.
	struct ReflectedBinding
	{
		BindingType type;
		uint8_t reg;
		std::string name;
	};
	bool ReflectBindings(std::span<const uint8_t> bytecode, std::vector<ReflectedBinding>& out);

	// 파일의 마지막 수정 시각(FILETIME을 64비트 값으로 변환). 파일이 없으면 0.
	uint64_t GetLastWriteTime(const std::wstring& path);

	// sourcePath(.hlsl 절대 경로)가 #include "…" 로 끌어오는 헤더 전부의 절대 경로를 돌려줌
	// (헤더가 include 하는 헤더까지 재귀).
	// .cso 신선도 검사와 핫리로드 감시가 씀.
	// MSBuild FxCompile 도 실제 include 만 의존성으로 추적하므로 같은 기준이어야 함 —
	// 폴더의 헤더 전부를 보면, 헤더 하나를 고치고 빌드했을 때 그 헤더를 안 쓰는 셰이더의 .cso 는
	// 빌드가 다시 만들지 않아 헤더보다 계속 오래되고, Debug 실행마다 소스에서 다시 컴파일됨.
	std::vector<std::wstring> ListIncludeFiles(const std::wstring& sourcePath);
}
