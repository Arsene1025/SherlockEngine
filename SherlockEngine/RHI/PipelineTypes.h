#pragma once
#include <cstdint>
#include <cstddef>
#include "RHI/Handle.h"

// API 중립 파이프라인 상태 기술.
//
// 이 헤더는 D3D 헤더를 include하지 않음. 필드 구성은 D3D12의
// D3D12_GRAPHICS_PIPELINE_STATE_DESC를 따름. D3D11에서 쓰지 않는 항목
// (rtvFormats, dsvFormat, sampleCount)도 지금부터 넣어 둠. D3D12 PSO는
// 이 항목 없이는 만들 수 없고, 나중에 추가하면 호출 코드를 전부 바꿔야 함.
//
// 모든 열거형은 uint8_t임. Desc를 해시 키로 쓰므로 크기가 작을수록 좋음.
//
// C++20: 하위 Desc(Rasterizer/DepthStencil/RenderTargetBlend/VertexAttribute)의
// operator== 는 `= default` 로 생성함. 멤버를 하나씩 나열한 비교 함수를 PipelineTypes.cpp 에
// 손으로 쓰던 것을 대체함 — 필드를 추가하면 비교에서 빠뜨리는 실수가 없어짐.
// PipelineStateDesc 자체는 default 로 만들 수 없음: 배열을 "쓰는 만큼(rtvCount 등)"만 비교해야 하기 때문.
// != 는 C++20 재작성 규칙으로 == 에서 자동으로 만들어지므로 따로 선언하지 않음.
//
// 호출 코드는 C++20 지정 초기화(designated initializer)로 채움:
//   TextureDesc d{ .width = 2048, .height = 2048, .format = Format::D32_FLOAT, .bindFlags = ... };
// 지정 초기화는 선언 순서를 따라야 하므로, 이 헤더의 필드 순서를 바꾸면 호출 코드가 컴파일되지 않음.
// 그것이 의도임 — D3D12 desc 처럼 "필드 순서가 계약"이 됨.

// 텍스처·정점 속성·인덱스의 데이터 형식. UNORM = 0~255 정수를 0~1 실수로 읽음.
enum class Format : uint8_t
{
	Unknown = 0,           // 미지정 (사용 안 하는 슬롯)
	R8G8B8A8_UNORM,        // 채널당 8비트 RGBA 색 (일반 백버퍼·텍스처)
	R8G8B8A8_UNORM_SRGB,   // 위와 같되 읽을 때 sRGB→선형, 쓸 때 선형→sRGB 변환
	D24_UNORM_S8_UINT,     // 깊이 24비트 + 스텐실 8비트
	D32_FLOAT,             // 깊이 32비트 실수 (스텐실 없음, 섀도맵 등)
	R32_FLOAT,             // float 1개
	R32G32_FLOAT,          // float2 (UV 등)
	R32G32B32_FLOAT,       // float3 (위치·노멀 등)
	R32G32B32A32_FLOAT,    // float4 (색·탄젠트 등)
	R16_UINT,              // 16비트 인덱스 (정점 65535개 이하)
	R32_UINT,              // 32비트 인덱스
	R16G16B16A16_FLOAT,    // half4 색. HDR 큐브맵·BRDF LUT (1.0 을 넘는 값을 담음, 최대 65504)
	// 아래는 G-buffer·SSAO·속도 버퍼용. 새 값은 끝에 붙임 (기존 값의 번호가 PSO 캐시 키에 들어감).
	R8_UNORM,            // 1채널 8비트 (AO, 마스크)
	R16_FLOAT,           // half 1개 (선형 깊이)
	R16G16_FLOAT,        // half2 (화면 공간 속도, 옥타헤드럴 노멀)
	R10G10B10A2_UNORM,   // 채널당 10비트 + 알파 2비트 (월드 노멀)
	R11G11B10_FLOAT,     // 알파 없는 HDR 색 (FP16 의 절반 크기)
	R8G8B8A8_UINT,       // 정수 4개 (스키닝 조인트 번호). 셰이더에서는 uint4 로 읽음
	// 블록 압축 텍스처 (샘플 전용, 4×4 텍셀 = 블록 하나).
	// 밉 0 의 가로·세로는 4 의 배수여야 함. 렌더 타깃·깊이로는 쓸 수 없음.
	BC1_UNORM,   // 8바이트/블록, RGB(+1비트 알파). 가장 작음
	BC1_UNORM_SRGB,
	BC3_UNORM,   // 16바이트/블록, RGBA (알파 보간)
	BC3_UNORM_SRGB,
	BC7_UNORM,        // 16바이트/블록, RGBA 고품질. 노멀·마스크 등 선형 데이터
	BC7_UNORM_SRGB,   // 위와 같되 색(알베도)
};

// 픽셀 하나의 바이트 수. 블록 압축과 Unknown 은 0 (픽셀 단위로 셀 수 없음).
constexpr uint32_t GetBytesPerPixel(Format format)
{
	switch (format)
	{
	case Format::R8_UNORM: return 1;
	case Format::R16_UINT:
	case Format::R16_FLOAT: return 2;
	case Format::R8G8B8A8_UNORM:
	case Format::R8G8B8A8_UNORM_SRGB:
	case Format::R8G8B8A8_UINT:
	case Format::D24_UNORM_S8_UINT:
	case Format::D32_FLOAT:
	case Format::R32_FLOAT:
	case Format::R32_UINT:
	case Format::R16G16_FLOAT:
	case Format::R10G10B10A2_UNORM:
	case Format::R11G11B10_FLOAT: return 4;
	case Format::R32G32_FLOAT:
	case Format::R16G16B16A16_FLOAT: return 8;
	case Format::R32G32B32_FLOAT: return 12;
	case Format::R32G32B32A32_FLOAT: return 16;
	default: return 0;
	}
}

// 화면에 보일 포맷 이름 (렌더 타깃에 쓰는 것만. 나머지는 "?").
constexpr const char* GetFormatName(Format format)
{
	switch (format)
	{
	case Format::R8_UNORM: return "R8";
	case Format::R16_FLOAT: return "R16F";
	case Format::R8G8B8A8_UNORM: return "RGBA8";
	case Format::R8G8B8A8_UNORM_SRGB: return "RGBA8 sRGB";
	case Format::D24_UNORM_S8_UINT: return "D24S8";
	case Format::D32_FLOAT: return "D32F";
	case Format::R32_FLOAT: return "R32F";
	case Format::R16G16_FLOAT: return "RG16F";
	case Format::R10G10B10A2_UNORM: return "RGB10A2";
	case Format::R11G11B10_FLOAT: return "R11G11B10F";
	case Format::R32G32_FLOAT: return "RG32F";
	case Format::R16G16B16A16_FLOAT: return "RGBA16F";
	case Format::R32G32B32A32_FLOAT: return "RGBA32F";
	default: return "?";
	}
}

// 블록 압축 포맷인가 (BC1/BC3/BC7). 새 BC 포맷을 추가하면 여기도 고침 — enum 번호 비교(>=)에 기대지 않음.
constexpr bool IsBlockCompressed(Format format)
{
	switch (format)
	{
	case Format::BC1_UNORM:
	case Format::BC1_UNORM_SRGB:
	case Format::BC3_UNORM:
	case Format::BC3_UNORM_SRGB:
	case Format::BC7_UNORM:
	case Format::BC7_UNORM_SRGB:
		return true;
	default:
		return false;
	}
}

enum class FillMode : uint8_t
{
	Solid,       // 삼각형 내부를 채움
	Wireframe,   // 모서리 선만 그림
};

enum class CullMode : uint8_t
{
	None,    // 컬링 안 함 (양면 다 그림)
	Front,   // 앞면을 버림
	Back,    // 뒷면을 버림 (기본)
};

// 깊이·스텐실 테스트 비교 함수. "새 값 <op> 기존 값"이 참이면 통과.
enum class CompareFunc : uint8_t
{
	Never,          // 항상 실패
	Less,           // 새 값 < 기존 값
	Equal,          // 새 값 == 기존 값
	LessEqual,      // 새 값 <= 기존 값 (스카이박스 등)
	Greater,        // 새 값 > 기존 값 (Reversed-Z)
	NotEqual,       // 새 값 != 기존 값
	GreaterEqual,   // 새 값 >= 기존 값
	Always,         // 항상 통과
};

enum class PrimitiveTopology : uint8_t
{
	TriangleList,    // 정점 3개씩 독립 삼각형
	TriangleStrip,   // 이전 2개 정점 + 새 정점 1개로 이어지는 삼각형
	LineList,        // 정점 2개씩 독립 선분
	PointList,       // 정점 하나하나가 점
};

// 블렌딩 계수. 최종 = Src * srcFactor <op> Dst * dstFactor (Src = 셰이더 출력, Dst = 렌더 타깃에 있던 값)
enum class BlendFactor : uint8_t
{
	Zero,          // 0
	One,           // 1
	SrcAlpha,      // 셰이더 출력의 알파
	InvSrcAlpha,   // 1 - 셰이더 출력의 알파
	SrcColor,      // 셰이더 출력의 색
	InvSrcColor,   // 1 - 셰이더 출력의 색
	DstAlpha,      // 렌더 타깃 알파
	InvDstAlpha,   // 1 - 렌더 타깃 알파
};

// 블렌딩에서 두 항을 합치는 연산.
enum class BlendOp : uint8_t
{
	Add,           // Src + Dst
	Subtract,      // Src - Dst
	RevSubtract,   // Dst - Src
	Min,           // min(Src, Dst) (계수 무시)
	Max,           // max(Src, Dst) (계수 무시)
};

// 정점 속성의 의미. HLSL 시맨틱 이름(POSITION, NORMAL ...)에 대응함.
enum class VertexSemantic : uint8_t
{
	Position,       // POSITION  위치
	Normal,         // NORMAL    법선
	Color,          // COLOR     정점 색
	TexCoord,       // TEXCOORD  UV
	Tangent,        // TANGENT   탄젠트 (노멀맵)
	BlendIndices,   // BLENDINDICES  스키닝 조인트 번호 (uint4)
	BlendWeights,   // BLENDWEIGHT   스키닝 가중치 (float4)
	Instance,       // INSTANCE      인스턴스 단위 값 (인스턴싱의 오브젝트 번호, uint). perInstance 속성에 씀
};

enum class ShaderStage : uint8_t
{
	Vertex,    // 정점 셰이더
	Pixel,     // 픽셀 셰이더
	Compute,   // 컴퓨트 셰이더 (cs_5_0). 그래픽스 PSO 가 아니라 ComputePipelineDesc 로 묶음
};

// 기본값은 "불투명, 깊이 테스트 켬, 뒷면 컬링, 솔리드".
// PipelineStateDesc d{};로 만들고 셰이더·정점 레이아웃만 채우면 일반적인 3D 드로우 설정이 됨.
struct RasterizerDesc
{
	FillMode fill = FillMode::Solid;
	CullMode cull = CullMode::Back;
	bool frontCounterClockwise = false;   // false = 시계방향이 앞면 (Luna GeometryGenerator 관례)
	bool depthClipEnable = true;          // near/far 평면 밖 픽셀을 잘라냄
	bool scissorEnable = false;           // 시저 사각형 밖 픽셀을 버림
	bool multisampleEnable = false;       // MSAA 타깃에서 사변형 라인 AA 사용
	bool antialiasedLineEnable = false;   // 선 그리기 AA (MSAA 꺼져 있을 때만 의미 있음)
	int32_t depthBias = 0;                // 깊이에 더하는 고정 오프셋 (섀도 아크네 방지)
	float depthBiasClamp = 0.0f;          // 바이어스 최대값 (0 = 제한 없음)
	float slopeScaledDepthBias = 0.0f;    // 경사가 급할수록 커지는 바이어스 배율

	// float 멤버는 값 비교임: -0.0f == 0.0f (해시도 -0.0f 를 0.0f 로 정규화하므로 일관됨).
	// NaN 은 자기 자신과도 다르지만 깊이 바이어스에 NaN 을 넣는 경우는 없음.
	bool operator==(const RasterizerDesc&) const = default;
};

// 스텐실 테스트 결과에 따라 스텐실 값을 어떻게 바꿀지. 참조값(ref)은 PSO 가 아니라 CommandList::SetStencilRef.
enum class StencilOp : uint8_t
{
	Keep,      // 그대로 둠
	Zero,      // 0
	Replace,   // 참조값으로 바꿈
	IncrSat,   // +1 (255 에서 멈춤)
	DecrSat,   // −1 (0 에서 멈춤)
	Invert,    // 비트 반전
	Incr,      // +1 (255 다음은 0)
	Decr,      // −1 (0 다음은 255)
};

// 면(앞·뒤) 하나의 스텐실 설정. 테스트: (ref & readMask) func (stencil & readMask).
// 기본값 = 아무것도 바꾸지 않음.
struct StencilFaceDesc
{
	StencilOp failOp = StencilOp::Keep;        // 스텐실 테스트 실패
	StencilOp depthFailOp = StencilOp::Keep;   // 스텐실 통과, 깊이 테스트 실패
	StencilOp passOp = StencilOp::Keep;        // 둘 다 통과
	CompareFunc func = CompareFunc::Always;    // 스텐실 비교 함수

	bool operator==(const StencilFaceDesc&) const = default;
};

struct DepthStencilDesc
{
	bool depthEnable = true;                     // 깊이 테스트 수행 여부
	bool depthWrite = true;                      // 통과한 픽셀의 깊이를 버퍼에 기록 (반투명은 보통 끔)
	CompareFunc depthFunc = CompareFunc::Less;   // 깊이 테스트 비교 함수
	bool stencilEnable = false;                  // 스텐실 테스트 수행 여부
	uint8_t stencilReadMask = 0xFF;              // 스텐실 비교 전에 AND 할 마스크
	uint8_t stencilWriteMask = 0xFF;             // 스텐실 기록 시 바꿀 비트
	StencilFaceDesc front;                       // 앞면 (RasterizerDesc::frontCounterClockwise 로 정해짐)
	StencilFaceDesc back;                        // 뒷면 (컬링을 끈 PSO 에서 뒷면 삼각형)

	bool operator==(const DepthStencilDesc&) const = default;
};

struct RenderTargetBlendDesc
{
	// 기본값(One, Zero, Add) = 셰이더 출력으로 덮어씀. 알파 블렌딩은 SrcAlpha, InvSrcAlpha, Add.
	bool blendEnable = false;                   // 꺼져 있으면 아래 계수 무시하고 덮어씀
	BlendFactor srcColor = BlendFactor::One;    // RGB: 셰이더 출력에 곱할 계수
	BlendFactor dstColor = BlendFactor::Zero;   // RGB: 렌더 타깃 값에 곱할 계수
	BlendOp colorOp = BlendOp::Add;             // RGB: 두 항을 합치는 연산
	BlendFactor srcAlpha = BlendFactor::One;    // A: 셰이더 출력 계수
	BlendFactor dstAlpha = BlendFactor::Zero;   // A: 렌더 타깃 계수
	BlendOp alphaOp = BlendOp::Add;             // A: 연산
	uint8_t writeMask = 0xF;                    // 기록할 채널 비트 (1=R, 2=G, 4=B, 8=A)

	bool operator==(const RenderTargetBlendDesc&) const = default;
};

constexpr uint32_t kMaxRenderTargets = 8;
constexpr uint32_t kMaxVertexAttributes = 8;
constexpr uint32_t kMaxBindingSets = 4;   // 파이프라인 하나가 쓰는 BindingLayout(=ResourceSet) 수 상한

struct BlendDesc
{
	bool alphaToCoverage = false;                  // 알파를 MSAA 커버리지 마스크로 변환 (풀·잎 등)
	bool independentBlend = false;                 // false면 rt[0] 설정을 모든 RT에 공통 적용
	RenderTargetBlendDesc rt[kMaxRenderTargets];   // 렌더 타깃별 블렌드 설정
};

struct VertexAttribute
{
	VertexSemantic semantic = VertexSemantic::Position;   // HLSL 시맨틱 이름
	uint8_t semanticIndex = 0;                            // 시맨틱 뒤 숫자 (TEXCOORD0, TEXCOORD1 ...)
	Format format = Format::Unknown;                      // 데이터 형식 (float3 = R32G32B32_FLOAT)
	uint16_t offset = 0;                                  // 정점 구조체 안의 바이트 오프셋 (offsetof)
	uint8_t inputSlot = 0;                                // 정점 버퍼 슬롯 번호 (버퍼 하나면 0)
	// true = 정점마다가 아니라 인스턴스마다 한 칸씩 나아감 (step rate 1).
	// DrawIndexedInstanced 의 startInstance 가 더해짐.
	// D3D11 D3D11_INPUT_PER_INSTANCE_DATA, D3D12 D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA.
	bool perInstance = false;

	bool operator==(const VertexAttribute&) const = default;
};

struct VertexLayoutDesc
{
	VertexAttribute attributes[kMaxVertexAttributes];   // 앞에서 attributeCount개만 유효
	uint8_t attributeCount = 0;                         // 실제 사용 중인 속성 수
	uint16_t stride = 0;                                // 정점 하나의 바이트 크기 (sizeof(Vertex))
};

struct PipelineStateDesc
{
	ShaderHandle vs;   // 정점 셰이더
	ShaderHandle ps;   // 픽셀 셰이더
	// D3D12의 pRootSignature 자리. 갱신 빈도별 BindingLayout(프레임/오브젝트/재질)을
	// 순서대로 나열한 것이 루트 시그니처 하나에 해당함. D3D11 PSO 생성에는 쓰이지 않지만
	// "이 파이프라인이 어떤 슬롯을 쓰는가"는 파이프라인의 속성이므로 Desc(해시 키)에 넣음.
	BindingLayoutHandle bindingLayouts[kMaxBindingSets];   // 앞에서 bindingLayoutCount개만 유효
	uint8_t bindingLayoutCount = 0;
	VertexLayoutDesc vertexLayout;                                  // 입력 레이아웃 (IA 단계)
	RasterizerDesc rasterizer;                                      // 래스터라이저 단계
	DepthStencilDesc depthStencil;                                  // 출력 병합: 깊이·스텐실
	BlendDesc blend;                                                // 출력 병합: 블렌드
	PrimitiveTopology topology = PrimitiveTopology::TriangleList;   // 정점을 어떤 도형으로 묶을지

	// D3D11은 아래 네 항목을 PSO 생성에 쓰지 않음. D3D12에서는 필수임.
	Format rtvFormats[kMaxRenderTargets] = { Format::R8G8B8A8_UNORM };   // 렌더 타깃별 포맷
	uint8_t rtvCount = 1;                                                // 동시에 쓰는 렌더 타깃 수 (MRT)
	Format dsvFormat = Format::D24_UNORM_S8_UINT;                        // 깊이 버퍼 포맷
	uint8_t sampleCount = 1;                                             // MSAA 샘플 수 (1 = 끔)

	// 필드 단위 해시·비교. 구조체를 통째로 memcmp/memcpy하면 패딩 바이트가
	// 섞여 같은 내용이 다른 키가 됨. PipelineTypes.cpp 참고.
	// operator!= 는 선언하지 않음 — C++20 이 == 에서 재작성함.
	uint64_t Hash() const;
	bool operator==(const PipelineStateDesc& other) const;
};

// unordered_map<PipelineStateDesc, ...>의 세 번째 템플릿 인자로 넘기는 해시 함수 객체.
struct PipelineStateDescHasher
{
	size_t operator()(const PipelineStateDesc& desc) const { return static_cast<size_t>(desc.Hash()); }
};

// 컴퓨트 PSO 주문서.
// 그래픽스 PSO 의 정점 레이아웃·래스터라이저·블렌드·RTV 포맷은 컴퓨트에 뜻이 없으므로
// PipelineStateDesc 에 끼우지 않고 따로 둠 (해시·비교에 의미 없는 필드가 섞이지 않게).
// D3D12 의 D3D12_COMPUTE_PIPELINE_STATE_DESC 와 같은 모양:
// 셰이더 하나 + 루트 시그니처(= BindingLayout 나열).
// Device::CreateComputePipeline 이 같은 Desc 면 같은 핸들을 돌려주고,
// InvalidatePipelines 가 그래픽스와 함께 비움.
struct ComputePipelineDesc
{
	ShaderHandle cs;                                       // ShaderStage::Compute 로 만든 셰이더
	BindingLayoutHandle bindingLayouts[kMaxBindingSets];   // 앞에서 bindingLayoutCount개만 유효. 인덱스 = SetComputeResourceSet 의 setIndex
	uint8_t bindingLayoutCount = 0;

	uint64_t Hash() const
	{
		uint64_t h = 0xCBF29CE484222325ull;   // FNV-1a 상수로 64비트 값 단위로 섞음 (PipelineStateDesc::Hash 는 boost 식 HashCombine — 방식이 다름)
		auto mix = [&h](uint64_t v)
		{
			h ^= v;
			h *= 1099511628211ull;
		};
		mix(cs.index);
		mix(cs.generation);
		mix(bindingLayoutCount);
		for (uint32_t i = 0; i < bindingLayoutCount && i < kMaxBindingSets; ++i)
		{
			mix(bindingLayouts[i].index);
			mix(bindingLayouts[i].generation);
		}
		return h;
	}
	bool operator==(const ComputePipelineDesc& o) const
	{
		if (cs != o.cs || bindingLayoutCount != o.bindingLayoutCount) return false;
		for (uint32_t i = 0; i < bindingLayoutCount && i < kMaxBindingSets; ++i)
		{
			if (bindingLayouts[i] != o.bindingLayouts[i]) return false;
		}
		return true;
	}
};

struct ComputePipelineDescHasher
{
	size_t operator()(const ComputePipelineDesc& desc) const { return static_cast<size_t>(desc.Hash()); }
};
