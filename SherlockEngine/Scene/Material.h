#pragma once
#include <string>
#include <DirectXMath.h>

// 재질(CPU 데이터). GPU 쪽(상수버퍼 핸들, 텍스처·샘플러 핸들, ResourceSet, PSO)은
// Renderer의 캐시가 가짐. Mesh ↔ GpuMesh 와 같은 방식으로 경계를 나눈 것임 (rendering-analysis D3).
//
// 텍스처는 핸들이 아니라 "이름"으로 참조함. Scene은 Device를 모르므로 파일을 열 수 없고,
// 이름 → TextureHandle 변환은 Renderer의 텍스처 캐시가 맡음.
//   - 파일 경로: Assets/Textures/ 기준 상대 경로 ("uv_checker.png")
//   - 에셋 경로: "asset:Models\Sponza\lion.jpg" — Assets/ 기준 상대 경로 (콘텐츠 브라우저 드롭)
//   - 내장 이름: "builtin:white", "builtin:checker", "builtin:gray128", "builtin:flatnormal",
//                "builtin:noise"(디졸브 기본 노이즈)
//   - 빈 문자열: 텍스처 없음 (알베도·금속성/거칠기·AO·발광은 1×1 흰색, 노멀 맵은 평평한 노멀로 대체)

enum class SamplerPreset : uint8_t
{
	LinearWrap,   // 3선형 + 반복. Material 구조체 기본값 (glTF 임포터는 보통 AnisotropicWrap, nearest 는 PointWrap, clamp 는 LinearClamp)
	LinearClamp,
	AnisotropicWrap,   // 비등방 16x. 바닥처럼 비스듬히 보는 면에 필요
	PointWrap,         // 최근접(픽셀 아트). 밉맵은 씀
	PointNoMip,        // 최근접 + 밉맵 끔. "밉맵이 없으면 어떻게 되나"의 대조군
};

// 셰이딩 모델. 빛을 어떤 식으로 계산할지 고름.
// (docs/features/character-materials/character-materials-plan.html)
//   Default  지금까지의 PBR (Cook-Torrance GGX + IBL)
//   Skin     디퍼드 프레임에서 확산광을 화면 공간으로 퍼뜨림 (분리형 SSS).
//            G-buffer GB4 에 ID 와 SSS 세기를 적음. 포워드 프레임에서는 Default 와 같음
//   Hair     두 갈래 Kajiya-Kay 반사 + 투과 + 디더 알파.
//            설정 hairDeferred 가 켜져 있으면(기본) G-buffer 로 가고, 끄면 포워드로 그림 (CanUseDeferred)
enum class ShadingModel : uint8_t
{
	Default,
	Skin,
	Hair,
};

// 머리카락 반사 모델 (docs/features/character-materials/character-materials-stage5-plan.html 3.5).
// 씬 JSON·glTF extras 이름: "kajiyaKay" | "marschner".
enum class HairModel : uint8_t
{
	KajiyaKay,
	Marschner,
};

struct Material
{
	std::string name;

	ShadingModel shadingModel = ShadingModel::Default;

	DirectX::XMFLOAT4 baseColor = DirectX::XMFLOAT4(1.0f, 1.0f, 1.0f, 1.0f);   // 정점 색·텍스처에 곱해짐

	// PBR (glTF metallic-roughness). Blinn-Phong 의 specularColor / shininess 를 대체함.
	// 직접광은 Cook-Torrance(GGX), 환경광은 IBL(split-sum) 이 이 두 값을 읽음 (BasicPixelShader.hlsl).
	float metallic = 0.0f;                                              // 0 = 유전체(F0 = 0.04), 1 = 금속(F0 = baseColor, 확산 없음)
	float roughness = 0.5f;                                             // 지각적 거칠기. GGX 의 α = roughness². IBL 반사 큐브의 밉도 이 값으로 고름
	DirectX::XMFLOAT3 emissive = DirectX::XMFLOAT3(0.0f, 0.0f, 0.0f);   // 스스로 내는 빛(선형, 1 을 넘어도 됨). 조명·그림자와 무관하게 더해짐

	std::string albedoTexture;   // 위 규칙을 따르는 이름. 비면 흰색
	bool albedoSrgb = true;      // 색 텍스처는 sRGB. 데이터 텍스처(노멀·마스크)는 false
	SamplerPreset sampler = SamplerPreset::LinearWrap;
	DirectX::XMFLOAT2 uvScale = DirectX::XMFLOAT2(1.0f, 1.0f);
	bool unlit = false;   // 조명 없이 알베도만 출력 (감마 검증용)

	// 노멀 맵. 항상 선형(sRGB 아님). 탄젠트 공간, +X = u 증가, +Y = v 증가(아래), +Z = 표면 밖.
	std::string normalTexture;     // 비면 평평한 노멀 (128,128,255)
	float normalStrength = 1.0f;   // xy 배율. 0 이면 노멀 맵을 무시한 것과 같음

	// PBR 텍스처. 계수(metallic·roughness·emissive)에 곱해짐 — glTF 규칙. 비면 흰색이라 계수가 그대로 쓰임.
	std::string metallicRoughnessTexture;   // 선형. G = roughness, B = metallic (glTF 채널 배치)
	std::string occlusionTexture;           // 선형. R = 앰비언트 오클루전. 환경광(IBL)에만 곱함
	float occlusionStrength = 1.0f;         // 0 = AO 무시, 1 = 텍스처 값 그대로
	std::string emissiveTexture;            // sRGB 색 텍스처

	// 반사 확장 (KHR_materials_ior, KHR_materials_specular).
	// 기본값(ior 1.5, specular 1, 흰색)은 F0 = 0.04 로 이전 동작과 같음.
	// 비금속:
	//   F0 = min(((ior-1)/(ior+1))² · specularColor, 1) · specularFactor
	//   F90 = specularFactor
	// 금속은 F0 = baseColor, F90 = 1 로 이 값들을 무시함.
	// 참고: Blender 는 Principled 의 Specular 를 ior 1000 + specularColor 로 내보냄.
	float ior = 1.5f;
	float specularFactor = 1.0f;
	DirectX::XMFLOAT3 specularColor = DirectX::XMFLOAT3(1.0f, 1.0f, 1.0f);
	std::string specularTexture;        // 선형. A = specularFactor 에 곱함
	std::string specularColorTexture;   // sRGB 색 텍스처. RGB = specularColor 에 곱함

	// 클리어코트 (KHR_materials_clearcoat). 기본 층 위에 얹는 얇은 투명 코팅(차 도장 등).
	// 별도의 GGX 반사 로브(F0 0.04)를 더하고, 기본 층은 코팅 프레넬만큼 줄임.
	// 코팅 노멀 맵이 없으면 노멀 맵이 아닌 기하 노멀을 씀. 0 = 끔.
	float clearcoatFactor = 0.0f;
	float clearcoatRoughness = 0.0f;
	float clearcoatNormalScale = 1.0f;
	std::string clearcoatTexture;            // 선형. R = clearcoatFactor 에 곱함
	std::string clearcoatRoughnessTexture;   // 선형. G = clearcoatRoughness 에 곱함
	std::string clearcoatNormalTexture;      // 선형 노멀 맵. 비면 평평한 노멀

	// 투과 (KHR_materials_transmission). 유리처럼 빛이 비치는 정도. 0 = 끔. 비금속에만 적용됨(금속은 0 으로 취급).
	// 이 엔진은 배경을 굴절시키지 않고, 투과를 알파 블렌딩(뒤에 있는 것이 그대로 비침)으로 근사함. 투과나 alphaBlend 재질은
	// 불투명 물체와 하늘을 다 그린 뒤 먼 것부터 블렌딩해서 그리고, 그림자는 만들지 않음.
	float transmissionFactor = 0.0f;
	std::string transmissionTexture;   // 선형. R = transmissionFactor 에 곱함
	bool alphaBlend = false;           // glTF alphaMode BLEND. 알파로 뒤와 섞음 (정렬된 별도 패스)

	// 알파 컷아웃 (glTF alphaMode MASK). 0 = 끔. 알베도 알파가 이 값보다 작은 픽셀은 버림(clip).
	// 그림자도 같은 알파로 구멍이 남 (그림자 패스의 알파 테스트 변형, Shaders/ShadowAlpha.hlsli).
	float alphaCutoff = 0.0f;

	// 디졸브 노이즈 (Dissolve 컴포넌트가 붙은 오브젝트에서만 쓰임).
	// (docs/features/object-highlight/object-highlight-record.html 7장)
	// 진행도는 오브젝트별(Dissolve 컴포넌트 → b1), 노이즈 무늬는 재질별.
	// 텍스처가 비어 있으면 엔진 기본 노이즈(builtin:noise)를 씀 —
	// 재질이 여러 개인 모델도 각 재질의 텍스처 칸을 채우지 않아도 디졸브가 동작함.
	// 노이즈 텍스처는 선형이며 R 채널을 읽음.
	// UV 는 uvScale 을 곱한 값에 dissolveNoiseScale 을 한 번 더 곱함.
	std::string dissolveNoiseTexture;
	float dissolveNoiseScale = 1.0f;

	// 디테일 노멀 (얼굴 모공처럼 촘촘히 반복하는 두 번째 노멀 맵).
	// 기본 노멀 위에 Reoriented Normal Mapping 으로 얹음. 디테일 UV = uvScale 을 곱한 UV × detailUvScale.
	// 마스크 R 만큼 섞음. 세기 0 이면 디테일을 읽지 않은 것과 같음 (이전 결과 그대로).
	std::string detailNormalTexture;   // 선형 노멀 맵. 비면 평평한 노멀
	std::string detailMaskTexture;     // 선형. R = 섞는 정도. 비면 흰색 (전체)
	float detailUvScale = 1.0f;
	float detailNormalStrength = 0.0f;

	// 패럴랙스 (offset limiting). 높이 맵을 보고 시선 방향으로 UV 를 밀어 표면이 들어가 보이게 함 (홍채).
	// 이 재질의 모든 텍스처 표본에 밀린 UV 를 씀. 그림자 알파 PS 는 밀지 않음. 0 = 끔.
	std::string heightTexture;   // 선형. R = 높이 (1 = 높음). 비면 패럴랙스 없음
	float parallaxScale = 0.0f;
	float parallaxRefPlane = 0.5f;   // 오프셋이 0 이 되는 높이
	int parallaxSteps = 0;           // POM (시차 차폐 매핑) 최대 표본 수. 0 = 오프셋 한 번 (stage5-plan 3.4)

	// 피부 SSS 세기(Skin) 또는 머리카락 투과 세기(Hair). 한 재질은 셰이딩 모델이 하나라 칸 하나를 나눠 씀.
	std::string subsurfaceTexture;   // 선형. R = 세기. 비면 흰색
	float subsurfaceStrength = 1.0f;   // Skin: SSS 세기 배율 (텍스처에 곱함, 0 이면 블러 폭 0)
	float skinTransmission = 0.0f;     // Skin: 투과 (얇은 곳이 역광에 비침) 세기. 텍스처 R 에 곱함. 0 = 끔 (stage5-plan 3.2)

	// 머리카락 (Hair). 가닥 방향 맵은 탄젠트 공간 방향
	// (노멀 맵과 같은 인코딩: RG 0..1 → −1..1, +X = u 증가, +Y = v 증가).
	// 비면 +V 를 가닥 방향으로 씀 (머리카락 카드는 보통 가닥이 V 를 따라 놓임, Shaders/Hair.hlsli).
	std::string hairDirectionTexture;
	DirectX::XMFLOAT2 hairShift = DirectX::XMFLOAT2(0.05f, -0.05f);   // 두 갈래 반사(1차 R·2차 TRT)의 접선을 노멀 쪽으로 기울이는 양
	float hairTransmission = 1.0f;                                     // 투과(역광) 세기 배율
	HairModel hairModel = HairModel::KajiyaKay;                        // 반사 모델 (stage5-plan 3.5)
	float hairScatter = 1.0f;                                          // Marschner 다중 산란 항의 배율 (0 ~ 2). 1 = Karis 근사 그대로

	// 파이프라인 상태에 영향을 주는 옵션. 값이 다르면 다른 PSO를 사용함.
	bool wireframe = false;
	bool doubleSided = false;   // 뒷면 컬링 끔
	// 그림자를 드리움. 끄면 그림자 맵(과 비 차폐 맵)에 그리지 않고 받기만 함 —
	// 빽빽한 풀처럼 작고 많은 물체의 그림자 비용을 덜 때.
	// PSO 에는 영향이 없음 (그림자 PSO 를 아예 만들지 않음).
	bool castShadows = true;

	// 모델에서 온 공유 재질의 출처 (Assets 기준 모델 경로 + 모델 안 재질 번호). Scene::AddModel 이 같은
	// 모델을 다시 놓을 때 이 키로 기존 재질을 찾아 공유함. 비어 있으면(-1) 공유 대상이 아님 — 직접 만든
	// 재질이거나 "Make unique" 로 분리된 복사본. 재질 JSON 에 함께 저장되어 씬을 불러온 뒤에도 공유가 이어짐.
	std::wstring modelPath;
	int modelMaterialIndex = -1;
};

// 씬 JSON·glTF extras 의 이름 ("default" | "skin" | "hair").
inline const char* ShadingModelName(ShadingModel model)
{
	switch (model)
	{
	case ShadingModel::Skin: return "skin";
	case ShadingModel::Hair: return "hair";
	default:                 return "default";
	}
}

inline const char* HairModelName(HairModel model)
{
	return model == HairModel::Marschner ? "marschner" : "kajiyaKay";
}

// 모르는 이름이면 false (out 은 그대로).
inline bool ParseHairModel(const std::string& name, HairModel& out)
{
	if (name == "kajiyaKay") { out = HairModel::KajiyaKay; return true; }
	if (name == "marschner") { out = HairModel::Marschner; return true; }
	return false;
}

// 모르는 이름이면 false (out 은 그대로).
inline bool ParseShadingModel(const std::string& name, ShadingModel& out)
{
	if (name == "default") { out = ShadingModel::Default; return true; }
	if (name == "skin") { out = ShadingModel::Skin; return true; }
	if (name == "hair") { out = ShadingModel::Hair; return true; }
	return false;
}

// 알파 블렌드나 투과가 있는 재질은 불투명 물체·하늘 뒤에 먼 것부터 블렌딩해서 그림.
inline bool IsBlended(const Material& material)
{
	return material.alphaBlend || material.transmissionFactor > 0.0f;
}
