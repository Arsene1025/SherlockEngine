#include "pch.h"
#include "Scene/Decal.h"
#include "Scene/GameObject.h"
#include <algorithm>
#include <cmath>

using namespace DirectX;

void ReflectDecalLook(PropertyVisitor& v, DecalLook& look)
{
	// 이름이 곧 씬 파일의 키. 바꾸면 기존 씬의 값이 기본값으로 돌아감.
	v.Asset("baseColorTexture", look.baseColorTexture, PropertyVisitor::AssetKind::Texture);
	v.Asset("normalTexture", look.normalTexture, PropertyVisitor::AssetKind::Texture);
	v.Asset("metallicRoughnessTexture", look.metallicRoughnessTexture, PropertyVisitor::AssetKind::Texture);
	v.Float3("size", look.size, 0.01f);
	v.Color("color", look.color);
	v.Float("metallic", look.metallic, 0.01f);
	v.Float("roughness", look.roughness, 0.01f);
	v.Float("normalStrength", look.normalStrength, 0.01f);
	v.Bool("affectColor", look.affectColor);
	v.Bool("affectNormal", look.affectNormal);
	v.Bool("affectRoughness", look.affectRoughness);
	v.Float("angleFadeStart", look.angleFadeStart, 0.5f);
	v.Float("angleFadeEnd", look.angleFadeEnd, 0.5f);
	v.Float("edgeFade", look.edgeFade, 0.01f);
	v.Float2("uvTiling", look.uvTiling, 0.01f);
	v.Float2("uvOffset", look.uvOffset, 0.01f);
	v.Int("sortOrder", look.sortOrder);
}

void Decal::Reflect(PropertyVisitor& v)
{
	ReflectDecalLook(v, *this);
}

Decal::Box Decal::ComputeBox(const GameObject& owner) const
{
	// 월드 행렬을 크기·회전·위치로 나누고, 크기는 절댓값만 씀 —
	// 음수 스케일(미러)이어도 상자의 감김 방향이 바뀌지 않음
	// (렌더러가 상자의 뒷면만 그리므로 감김이 뒤집히면 데칼이 사라짐).
	XMVECTOR scale, rotation, translation;
	if (!XMMatrixDecompose(&scale, &rotation, &translation, owner.GetWorldMatrix()))
	{
		scale = XMVectorSplatOne();
		rotation = XMQuaternionIdentity();
		const XMFLOAT3 position = owner.GetWorldPosition();
		translation = XMLoadFloat3(&position);
	}
	XMFLOAT3 s;
	XMStoreFloat3(&s, XMVectorAbs(scale));
	Box box;
	box.extent = XMFLOAT3(std::clamp(size.x, 0.01f, 100.0f) * s.x, std::clamp(size.y, 0.01f, 100.0f) * s.y, std::clamp(size.z, 0.01f, 100.0f) * s.z);
	box.extent = XMFLOAT3((std::max)(box.extent.x, 1e-4f), (std::max)(box.extent.y, 1e-4f), (std::max)(box.extent.z, 1e-4f));
	XMFLOAT3 center;
	XMStoreFloat3(&center, translation);
	return MakeBox(XMMatrixRotationQuaternion(XMQuaternionNormalize(rotation)), center, box.extent);
}

Decal::Box Decal::MakeBox(FXMMATRIX rotation, const XMFLOAT3& center, const XMFLOAT3& extent)
{
	Box box;
	box.extent = extent;
	box.center = center;
	const XMMATRIX decalToWorld = XMMatrixScaling(extent.x, extent.y, extent.z) * rotation * XMMatrixTranslation(center.x, center.y, center.z);
	XMStoreFloat4x4(&box.decalToWorld, decalToWorld);
	XMStoreFloat4x4(&box.worldToDecal, XMMatrixInverse(nullptr, decalToWorld));
	XMStoreFloat3(&box.axis[0], XMVector3Normalize(rotation.r[0]));
	XMStoreFloat3(&box.axis[1], XMVector3Normalize(rotation.r[1]));
	XMStoreFloat3(&box.axis[2], XMVector3Normalize(rotation.r[2]));
	return box;
}

SHERLOCK_BEHAVIOUR(Decal)
