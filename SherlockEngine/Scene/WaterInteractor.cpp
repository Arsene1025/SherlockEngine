#include "pch.h"
#include "Scene/WaterInteractor.h"
#include "Scene/GameObject.h"
#include "Scene/SkinPose.h"
#include "Graphics/Model.h"
#include <algorithm>
#include <cctype>

using namespace DirectX;

namespace
{
	std::string ToLower(std::string text)
	{
		std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return text;
	}

	// "toe, foot" → { "toe", "foot" } (소문자, 앞뒤 공백 뺌, 빈 칸 버림)
	std::vector<std::string> SplitNames(const std::string& names)
	{
		std::vector<std::string> result;
		size_t start = 0;
		while (start <= names.size())
		{
			size_t end = names.find(',', start);
			if (end == std::string::npos) end = names.size();
			std::string token = names.substr(start, end - start);
			const size_t first = token.find_first_not_of(" \t");
			const size_t last = token.find_last_not_of(" \t");
			if (first != std::string::npos)
			{
				result.push_back(ToLower(token.substr(first, last - first + 1)));
			}
			start = end + 1;
		}
		return result;
	}
}

void WaterInteractor::Reflect(PropertyVisitor& v)
{
	// 이름이 곧 씬 파일의 키. 바꾸면 기존 씬의 값이 기본값으로 돌아감.
	v.Float("radius", radius, 0.005f);
	v.Float("strength", strength, 0.01f);
	v.Bool("useFeet", useFeet);
	v.String("footNames", footNames);
	v.Float("contactHeight", contactHeight, 0.005f);
	v.JointPoints("points", points);
}

void WaterInteractor::CollectFeet(const Scene& scene, const GameObject& owner, std::vector<Foot>& out) const
{
	out.clear();
	const float baseRadius = std::clamp(radius, 0.02f, 1.0f);
	if (useFeet)
	{
		const Model* model = nullptr;
		const ModelSkin* skin = nullptr;
		const GameObject* skinned = FindSkinnedDescendant(owner);
		if (skinned != nullptr)
		{
			skin = FindObjectSkin(scene, *skinned, model);
		}
		const bool posed = skin != nullptr && skinned->GetSkeletonPose().jointToObject.size() == skin->joints.size();
		if (!points.empty())
		{
			// 접촉점 목록: 못 찾은 점은 건너뜀 (오브젝트 위치로 대신하지 않음)
			if (!posed) return;
			for (size_t i = 0; i < points.size() && i < kMaxFeet; ++i)
			{
				const JointPoint& point = points[i];
				const int joint = FindJointIndex(*model, *skin, point.joint);
				XMFLOAT3 p;
				if (!JointPointWorld(*skinned, joint, point.offset, p)) continue;
				const float r = point.radius > 0.0f ? std::clamp(point.radius, 0.02f, 1.0f) : baseRadius;
				out.push_back(Foot{ p, r, static_cast<uint32_t>(i) });
			}
			return;
		}
		if (posed)
		{
			const std::vector<std::string> names = SplitNames(footNames);
			for (size_t j = 0; j < skin->joints.size() && out.size() < kMaxFeet; ++j)
			{
				const uint32_t node = skin->joints[j];
				if (node >= model->nodes.size()) continue;
				const std::string jointName = ToLower(model->nodes[node].name);
				const bool match = std::any_of(names.begin(), names.end(), [&](const std::string& n) { return jointName.find(n) != std::string::npos; });
				if (!match) continue;
				XMFLOAT3 p;
				if (!JointPointWorld(*skinned, static_cast<int>(j), XMFLOAT3(0.0f, 0.0f, 0.0f), p)) continue;
				out.push_back(Foot{ p, baseRadius, static_cast<uint32_t>(out.size()) });
			}
		}
	}
	if (out.empty())
	{
		out.push_back(Foot{ owner.GetWorldPosition(), baseRadius, 0 });
	}
}

SHERLOCK_BEHAVIOUR(WaterInteractor)
