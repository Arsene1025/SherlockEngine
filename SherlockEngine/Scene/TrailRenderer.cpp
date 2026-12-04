#include "pch.h"
#include "Scene/TrailRenderer.h"

void TrailRenderer::Reflect(PropertyVisitor& v)
{
	// 이름이 곧 씬 파일의 키. 바꾸면 기존 씬의 값이 기본값으로 돌아감.
	v.Float3("start", start, 0.01f);
	v.Float3("end", end, 0.01f);
	v.Bool("emitting", emitting);
	v.Float("lifetime", lifetime, 0.01f);
	v.Float("minDistance", minDistance, 0.001f);
	v.Float("subdivLength", subdivLength, 0.005f);
	v.Int("maxSections", maxSections);
	v.Float("breakDistance", breakDistance, 0.05f);
	v.Float3("color", color, 0.01f);
	v.Float("intensity", intensity, 0.05f);
	v.Float("opacity", opacity, 0.01f);
	v.Int("blendMode", blendMode);
	v.Float("headGlow", headGlow, 0.05f);
	v.Float("streaks", streaks, 0.5f);
	v.Float("erosion", erosion, 0.01f);
	v.Float3("drift", drift, 0.01f);
	v.Float("softness", softness, 0.01f);
}

SHERLOCK_BEHAVIOUR(TrailRenderer)
