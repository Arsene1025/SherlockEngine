#include "pch.h"
#include "Scene/JointPoint.h"
#include <nlohmann/json.hpp>

std::string JointPointsEncode(const std::vector<JointPoint>& points)
{
	nlohmann::json array = nlohmann::json::array();
	for (const JointPoint& p : points)
	{
		nlohmann::json j;
		j["joint"] = p.joint;
		j["offset"] = nlohmann::json::array({ p.offset.x, p.offset.y, p.offset.z });
		j["radius"] = p.radius;
		array.push_back(std::move(j));
	}
	return array.dump();
}

void JointPointsDecode(std::vector<JointPoint>& points, const std::string& text)
{
	nlohmann::json array;
	try
	{
		array = nlohmann::json::parse(text);
	}
	catch (...)
	{
		return;
	}
	if (!array.is_array()) return;
	points.clear();
	for (const nlohmann::json& j : array)
	{
		if (!j.is_object()) continue;
		JointPoint p;
		if (j.contains("joint") && j["joint"].is_string())
		{
			p.joint = j["joint"].get<std::string>();
		}
		if (j.contains("offset") && j["offset"].is_array() && j["offset"].size() >= 3)
		{
			const nlohmann::json& o = j["offset"];
			if (o[0].is_number() && o[1].is_number() && o[2].is_number())
			{
				p.offset = DirectX::XMFLOAT3(o[0].get<float>(), o[1].get<float>(), o[2].get<float>());
			}
		}
		if (j.contains("radius") && j["radius"].is_number())
		{
			p.radius = j["radius"].get<float>();
		}
		points.push_back(std::move(p));
	}
}
