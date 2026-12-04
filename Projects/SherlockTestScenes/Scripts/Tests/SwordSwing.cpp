#include "pch.h"
#include "SwordSwing.h"
#include "Scene/TrailRenderer.h"
#include <algorithm>
#include <cmath>

void SwordSwing::Reflect(PropertyVisitor& v)
{
	v.Float("swingAngle", swingAngle, 1.0f);
	v.Float("swingTime", swingTime, 0.01f);
	v.Float("holdTime", holdTime, 0.01f);
	v.Float("tilt", tilt, 1.0f);
	v.Float("heading", heading, 1.0f);
	v.Float("trailTail", trailTail, 0.01f);
}

void SwordSwing::Start()
{
	m_elapsed = 0.0f;
	Update(0.0f);   // 첫 프레임부터 휘두르기 시작 자세 (에디터 자세에서 튀지 않게)
}

void SwordSwing::Update(float dt)
{
	const float swing = (std::max)(swingTime, 0.01f);
	const float hold = (std::max)(holdTime, 0.0f);
	const float cycle = 2.0f * (swing + hold);
	m_elapsed = std::fmod(m_elapsed + dt, cycle);

	// 주기 = [앞으로 쓰기][쉬기][뒤로 쓰기][쉬기]. half = 지금 반주기 안 시간
	const bool backward = m_elapsed >= swing + hold;
	const float half = backward ? m_elapsed - (swing + hold) : m_elapsed;
	const float p = (std::min)(half / swing, 1.0f);
	//0.5 − 0.5 cos(πp): 가운데가 가장 빠름 (휘두르기 같은 가속·감속)
	const float eased = 0.5f - 0.5f * std::cos(DirectX::XM_PI * p);
	const float from = backward ? 0.5f : -0.5f;
	const float roll = DirectX::XMConvertToRadians(swingAngle * (from + (backward ? -eased : eased)));
	GetTransform().SetRotation(DirectX::XMConvertToRadians(tilt), DirectX::XMConvertToRadians(heading), roll);

	if (TrailRenderer* trail = GetOwner().GetBehaviour<TrailRenderer>())
	{
		trail->emitting = half < swing + (std::max)(trailTail, 0.0f);
	}
}

SHERLOCK_SCRIPT(SwordSwing)
