#include "pch.h"
#include "Scene/WaterInteractor.h"

void WaterInteractor::Reflect(PropertyVisitor& v)
{
	// 이름이 곧 씬 파일의 키. 바꾸면 기존 씬의 값이 기본값으로 돌아감.
	v.Float("radius", radius, 0.005f);
	v.Float("strength", strength, 0.01f);
	v.Bool("useFeet", useFeet);
	v.String("footNames", footNames);
	v.Float("contactHeight", contactHeight, 0.005f);
}

SHERLOCK_BEHAVIOUR(WaterInteractor)
