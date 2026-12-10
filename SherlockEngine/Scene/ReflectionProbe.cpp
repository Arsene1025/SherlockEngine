#include "pch.h"
#include "Scene/ReflectionProbe.h"
#include "Scene/GameObject.h"
#include <algorithm>

using namespace DirectX;

void ReflectionProbe::Reflect(PropertyVisitor& v)
{
	// 이름이 곧 씬 파일의 키. 바꾸면 기존 씬의 값이 기본값으로 돌아감. captureRequest 는 저장하지 않음.
	v.Float3("boxSize", boxSize, 0.05f);
	v.Float3("boxOffset", boxOffset, 0.05f);
	v.Float("blendDistance", blendDistance, 0.01f);
	v.Float("intensity", intensity, 0.01f);
}

ReflectionProbe::Volume ReflectionProbe::ComputeVolume(const GameObject& owner) const
{
	const XMFLOAT3 position = owner.GetWorldPosition();
	const XMFLOAT3 half(std::clamp(boxSize.x, 0.1f, 500.0f) * 0.5f, std::clamp(boxSize.y, 0.1f, 500.0f) * 0.5f, std::clamp(boxSize.z, 0.1f, 500.0f) * 0.5f);
	const XMFLOAT3 center(position.x + boxOffset.x, position.y + boxOffset.y, position.z + boxOffset.z);
	Volume volume;
	volume.boxMin = XMFLOAT3(center.x - half.x, center.y - half.y, center.z - half.z);
	volume.boxMax = XMFLOAT3(center.x + half.x, center.y + half.y, center.z + half.z);
	volume.capture = position;
	volume.blendDistance = std::clamp(blendDistance, 0.0f, 10.0f);
	volume.intensity = std::clamp(intensity, 0.0f, 4.0f);
	return volume;
}

SHERLOCK_BEHAVIOUR(ReflectionProbe)
