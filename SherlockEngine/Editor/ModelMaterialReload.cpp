#include "pch.h"
#include "Editor/ModelMaterialReload.h"
#include "Scene/Scene.h"
#include "Graphics/Model.h"
#include "Core/Paths.h"
#include "Core/Log.h"
#include <format>
#include <type_traits>

using namespace DirectX;

namespace ModelMaterialReload
{
	namespace
	{
		// 필드 하나의 비교·복사·표시. 재질 편집기의 ApplyChangedFields 와 같은 필드에 텍스처 이름·샘플러를 더한 목록 —
		// 다시 읽기는 텍스처도 바꿈. 이름·출처(modelPath·modelMaterialIndex)는 비교하지 않음.
		struct Field
		{
			const char* name;
			bool isTexture;
			bool (*equal)(const Material&, const Material&);
			void (*copy)(const Material& from, Material& to);
			std::string (*format)(const Material&);
		};

		template <class T> bool Same(const T& a, const T& b) { return a == b; }
		bool Same(const XMFLOAT2& a, const XMFLOAT2& b) { return a.x == b.x && a.y == b.y; }
		bool Same(const XMFLOAT3& a, const XMFLOAT3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
		bool Same(const XMFLOAT4& a, const XMFLOAT4& b) { return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }

		std::string Text(float v) { return std::format("{:.4g}", v); }
		std::string Text(int v) { return std::to_string(v); }
		std::string Text(bool v) { return v ? "true" : "false"; }
		std::string Text(const std::string& v) { return v.empty() ? "(none)" : v; }
		std::string Text(const XMFLOAT2& v) { return std::format("({:.4g}, {:.4g})", v.x, v.y); }
		std::string Text(const XMFLOAT3& v) { return std::format("({:.4g}, {:.4g}, {:.4g})", v.x, v.y, v.z); }
		std::string Text(const XMFLOAT4& v) { return std::format("({:.4g}, {:.4g}, {:.4g}, {:.4g})", v.x, v.y, v.z, v.w); }
		std::string Text(ShadingModel v) { return ShadingModelName(v); }
		std::string Text(HairModel v) { return HairModelName(v); }
		std::string Text(SamplerPreset v) { return std::to_string(static_cast<int>(v)); }

		template <auto Member>
		Field Make(const char* name)
		{
			using T = std::remove_cvref_t<decltype(std::declval<Material>().*Member)>;
			return Field{
				name,
				std::is_same_v<T, std::string>,
				[](const Material& a, const Material& b) { return Same(a.*Member, b.*Member); },
				[](const Material& from, Material& to) { to.*Member = from.*Member; },
				[](const Material& m) { return Text(m.*Member); },
			};
		}

		const std::vector<Field>& Fields()
		{
			static const std::vector<Field> fields = {
				Make<&Material::shadingModel>("shadingModel"),
				Make<&Material::baseColor>("baseColor"),
				Make<&Material::metallic>("metallic"),
				Make<&Material::roughness>("roughness"),
				Make<&Material::emissive>("emissive"),
				Make<&Material::albedoTexture>("albedoTexture"),
				Make<&Material::albedoSrgb>("albedoSrgb"),
				Make<&Material::sampler>("sampler"),
				Make<&Material::uvScale>("uvScale"),
				Make<&Material::unlit>("unlit"),
				Make<&Material::normalTexture>("normalTexture"),
				Make<&Material::normalStrength>("normalStrength"),
				Make<&Material::metallicRoughnessTexture>("metallicRoughnessTexture"),
				Make<&Material::occlusionTexture>("occlusionTexture"),
				Make<&Material::occlusionStrength>("occlusionStrength"),
				Make<&Material::emissiveTexture>("emissiveTexture"),
				Make<&Material::ior>("ior"),
				Make<&Material::specularFactor>("specularFactor"),
				Make<&Material::specularColor>("specularColor"),
				Make<&Material::specularTexture>("specularTexture"),
				Make<&Material::specularColorTexture>("specularColorTexture"),
				Make<&Material::clearcoatFactor>("clearcoatFactor"),
				Make<&Material::clearcoatRoughness>("clearcoatRoughness"),
				Make<&Material::clearcoatNormalScale>("clearcoatNormalScale"),
				Make<&Material::clearcoatTexture>("clearcoatTexture"),
				Make<&Material::clearcoatRoughnessTexture>("clearcoatRoughnessTexture"),
				Make<&Material::clearcoatNormalTexture>("clearcoatNormalTexture"),
				Make<&Material::transmissionFactor>("transmissionFactor"),
				Make<&Material::transmissionTexture>("transmissionTexture"),
				Make<&Material::alphaBlend>("alphaBlend"),
				Make<&Material::alphaCutoff>("alphaCutoff"),
				Make<&Material::dissolveNoiseTexture>("dissolveNoiseTexture"),
				Make<&Material::dissolveNoiseScale>("dissolveNoiseScale"),
				Make<&Material::detailNormalTexture>("detailNormalTexture"),
				Make<&Material::detailMaskTexture>("detailMaskTexture"),
				Make<&Material::detailUvScale>("detailUvScale"),
				Make<&Material::detailNormalStrength>("detailNormalStrength"),
				Make<&Material::heightTexture>("heightTexture"),
				Make<&Material::parallaxScale>("parallaxScale"),
				Make<&Material::parallaxRefPlane>("parallaxRefPlane"),
				Make<&Material::parallaxSteps>("parallaxSteps"),
				Make<&Material::subsurfaceTexture>("subsurfaceTexture"),
				Make<&Material::subsurfaceStrength>("subsurfaceStrength"),
				Make<&Material::skinTransmission>("skinTransmission"),
				Make<&Material::hairDirectionTexture>("hairDirectionTexture"),
				Make<&Material::hairShift>("hairShift"),
				Make<&Material::hairTransmission>("hairTransmission"),
				Make<&Material::hairModel>("hairModel"),
				Make<&Material::hairScatter>("hairScatter"),
				Make<&Material::wireframe>("wireframe"),
				Make<&Material::doubleSided>("doubleSided"),
				Make<&Material::castShadows>("castShadows"),
			};
			return fields;
		}
	}

	size_t FieldCount() { return Fields().size(); }
	const char* FieldName(size_t field) { return Fields()[field].name; }
	std::string FormatField(size_t field, const Material& material) { return Fields()[field].format(material); }

	bool Prepare(const Scene& scene, const std::wstring& modelPath, Result& out)
	{
		out = Result{};
		out.modelPath = modelPath;
		const std::string pathText = Log::ToUtf8(modelPath.c_str());

		// 씬에 있는 이 모델의 공유 재질 (modelMaterialIndex 순서는 상관없음)
		std::vector<const Material*> sceneMaterials;
		for (const auto& material : scene.GetMaterials())
		{
			if (material->modelMaterialIndex >= 0 && scene.FindModelMaterial(modelPath, material->modelMaterialIndex) == material.get())
			{
				sceneMaterials.push_back(material.get());
			}
		}
		out.sceneMaterials = sceneMaterials.size();
		if (sceneMaterials.empty())
		{
			out.warnings.push_back(std::format("no shared materials of {} in the scene", pathText));
			return false;
		}

		auto model = std::make_shared<Model>();
		ModelLoader::Options options;   // AssetManager::GetModel 과 같은 기본값
		if (!ModelLoader::LoadGltf(Paths::GetAssetPath(modelPath.c_str()), options, *model))
		{
			out.warnings.push_back(std::format("failed to load {}", pathText));
			return false;
		}
		model->sourcePath = modelPath;
		out.loaded = true;
		out.modelMaterials = model->materials.size();

		// 짝: 번호 (modelMaterialIndex).
		// 재질 수가 같으면 번호만으로, 다르면 그 번호의 glTF 재질 이름이 같을 때만 번호로 —
		// "Make unique" 로 씬의 공유 재질이 줄어든 경우가 여기에 듦.
		// 번호가 맞지 않는 것만 이름이 같은 것끼리 (glTF 안에서 이름이 겹치면 짝짓지 않음).
		const bool sameCount = model->materials.size() == sceneMaterials.size();
		bool warnedByName = false;
		for (const Material* current : sceneMaterials)
		{
			const Material* incoming = nullptr;
			const int index = current->modelMaterialIndex;
			if (index < static_cast<int>(model->materials.size()) && (sameCount || model->materials[index].name == current->name))
			{
				incoming = &model->materials[index];
			}
			else
			{
				if (!warnedByName)
				{
					warnedByName = true;
					out.warnings.push_back(std::format("materials changed ({} shared in scene, {} in glTF): pairing the rest by name", sceneMaterials.size(), model->materials.size()));
				}
				for (const Material& candidate : model->materials)
				{
					if (candidate.name != current->name) continue;
					if (incoming != nullptr)
					{
						incoming = nullptr;
						out.warnings.push_back(std::format("'{}' appears more than once in glTF: skipped", current->name));
						break;
					}
					incoming = &candidate;
				}
			}
			if (incoming == nullptr)
			{
				out.warnings.push_back(std::format("'{}' (#{}) has no match in glTF: skipped", current->name, current->modelMaterialIndex));
				continue;
			}
			const size_t pairIndex = out.pairs.size();
			out.pairs.push_back(Pair{ .sceneIndex = current->modelMaterialIndex, .name = current->name, .incoming = *incoming });
			for (size_t f = 0; f < Fields().size(); ++f)
			{
				if (!Fields()[f].equal(*current, *incoming))
				{
					out.changes.push_back(FieldChange{ .pair = pairIndex, .field = f });
				}
			}
		}
		out.model = model;
		return true;
	}

	size_t Apply(Scene& scene, const Result& result)
	{
		size_t applied = 0;
		bool texture = false;
		for (const FieldChange& change : result.changes)
		{
			if (!change.apply) continue;
			const Pair& pair = result.pairs[change.pair];
			Material* target = scene.FindModelMaterial(result.modelPath, pair.sceneIndex);
			if (target == nullptr) continue;   // 그 사이 재질이 사라짐 (Make unique·되돌리기)
			const Field& field = Fields()[change.field];
			field.copy(pair.incoming, *target);
			texture = texture || field.isTexture;
			++applied;
		}
		if (texture && result.model != nullptr)
		{
			scene.AddModelImages(*result.model);   // 새 이름의 모델 이미지 (이미 있는 이름은 건너뜀 — 내용이 바뀌어도 그대로)
		}
		return applied;
	}
}
