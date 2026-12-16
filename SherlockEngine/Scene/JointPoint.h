#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include <string>
#include <vector>
#include <DirectXMath.h>

// 스켈레톤 조인트에 붙인 점 하나.
// (docs/features/water-contact-points/water-contact-points-plan.html 3.2)
// 조인트는 이름으로 고름 (정확히 같은 문자열, 대소문자 구분, 같은 이름이 둘이면 첫 번째).
// 번호는 다시 임포트하면 바뀔 수 있어 저장하지 않음.
// 월드 위치 = 조인트 위치 + 정규화된 조인트 회전 축 기준 offset (단위: 미터).
// 모델·오브젝트 스케일은 offset 에 들어가지 않음 (Scene/SkinPose.h 의 JointPointWorld).
// 지금 쓰는 곳: WaterInteractor::points (웅덩이 파동의 발).
struct JointPoint
{
	std::string joint;                         // 조인트 이름 그대로 (예: "ball_l", "mixamorig:LeftToeBase")
	DirectX::XMFLOAT3 offset{ 0.0f, 0.0f, 0.0f };   // 조인트 회전 축 기준, 미터
	float radius = 0.0f;                       // 점 크기 (m). 0 이면 쓰는 컴포넌트의 기본값

	bool operator==(const JointPoint&) const = default;
};

// 목록 ↔ JSON 배열 텍스트 [{"joint":…,"offset":[x,y,z],"radius":r}, …].
// PropertyVisitor::JointPoints 의 기본 구현과 씬 파일이 씀.
// Decode 는 배열이 아니면 목록을 그대로 두고, 객체가 아닌 항목은 버림. 빠진 칸은 기본값.
SHERLOCK_API std::string JointPointsEncode(const std::vector<JointPoint>& points);
SHERLOCK_API void JointPointsDecode(std::vector<JointPoint>& points, const std::string& text);
