#pragma once
#include <cstddef>
#include <memory>
#include <string>
#include <vector>
#include "Scene/Material.h"

class Scene;
struct Model;

// 모델에서 재질 다시 읽기
// (docs/features/character-materials/character-materials-stage5-plan.html 3.3).
// 사용자가 glTF 를 다시 내보낸 뒤, 이미 씬에 놓인 모델 공유 재질에 새 값을 반영함.
// 씬 JSON 이 재질 값을 들고 있으므로 모델을 다시 놓지 않는 한 glTF 의 변경이 들어오지 않았음.
//   1) Prepare: glTF 를 임시로 읽어 씬 재질과 필드마다 비교함.
//      AssetManager 캐시는 건드리지 않음 (이미 놓인 메시가 캐시의 모델을 가리킴).
//      짝은 modelMaterialIndex 로 맞춤 (재질 수가 다르면 그 번호의 이름도 같을 때만).
//      번호로 짝지을 수 없는 재질은 경고를 남기고 그 재질들만 이름이 같은 것끼리 짝지으며,
//      이름으로도 짝을 못 찾은 재질은 경고하고 건너뜀.
//   2) 사용자가 필드마다 고름 (기본 모두). Apply 가 고른 필드만 씬 재질에 씀.
//      되돌리기는 호출 쪽이 RunCommand 로 감쌈.
// 이름이 같고 내용만 바뀐 텍스처, 바뀐 메시는 반영하지 않음 (캐시가 그대로).
namespace ModelMaterialReload
{
	struct FieldChange
	{
		size_t pair = 0;     // Result::pairs 의 인덱스
		size_t field = 0;    // FieldCount() 안의 번호
		bool apply = true;   // 화면의 체크박스
	};

	struct Pair
	{
		int sceneIndex = -1;   // 씬 재질의 modelMaterialIndex (Apply 때 다시 찾음 — 그 사이 되돌리기로 씬이 다시 만들어져도 안전)
		std::string name;      // 씬 재질 이름 (표시용)
		Material incoming;     // glTF 에서 읽은 값
	};

	struct Result
	{
		std::wstring modelPath;   // Assets 기준
		bool loaded = false;      // glTF 를 읽었는가
		size_t sceneMaterials = 0;   // 씬에 있는 이 모델의 공유 재질 수
		size_t modelMaterials = 0;   // glTF 의 재질 수
		std::vector<Pair> pairs;
		std::vector<FieldChange> changes;
		std::vector<std::string> warnings;
		std::shared_ptr<const Model> model;   // 임시로 읽은 모델. Apply 가 텍스처 필드를 쓰면 이 모델의 이미지를 씬에 더함 (바이트는 함께 소유)
	};

	size_t FieldCount();
	const char* FieldName(size_t field);
	std::string FormatField(size_t field, const Material& material);

	// 실패(파일 없음·파싱 오류)하면 loaded = false, warnings 에 이유.
	bool Prepare(const Scene& scene, const std::wstring& modelPath, Result& out);
	// apply 인 변경만 씀. 쓴 필드 수를 돌려줌. 텍스처 필드를 썼으면 모델 이미지를 씬에 더함.
	size_t Apply(Scene& scene, const Result& result);
}
