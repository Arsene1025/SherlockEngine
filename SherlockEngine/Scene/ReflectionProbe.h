#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"
#include <cstdint>
#include <DirectXMath.h>

class GameObject;

// 로컬 리플렉션 프로브 (docs/features/puddle-water/reflection-probe-plan.html).
// 화면 공간 반사(SSR)가 실패한 픽셀과 SSR 대상이 아닌 반사가
// 하늘 큐브맵 대신 이 프로브가 찍은 큐브맵을 씀 (반사 단계: SSR → 프로브 → 하늘).
//
// 찍는 자리: 이 오브젝트의 월드 위치.
// 렌더러(Graphics/RendererReflectionProbe.cpp)가 그 자리에서 6 방향으로 정적 장면을 그려
// 큐브를 만들고 거칠기별로 흐림.
// 다시 찍는 때: 프로브가 생길 때, 위치가 바뀔 때,
// 인스펙터의 Recapture 버튼(captureRequest)을 누를 때, 씬을 다시 열 때.
//
// 투영 상자: 월드 축 정렬 상자
// (중심 = 위치 + boxOffset, 크기 boxSize, 오브젝트 회전·스케일은 무시).
// 반사 광선이 이 상자 벽에 닿는 점의 방향으로 큐브를 읽음 (박스 투영) —
// 상자를 방의 벽·바닥에 맞추면 반사된 벽이 실제 자리에 머묾.
//
// 영향 범위: 투영 상자를 blendDistance 만큼 바깥으로 넓힌 것.
// 상자 안은 무게 1, 넓힌 끝에서 0.
//
// 이 컴포넌트는 값만 들고 있음 (Update 없음).
class SHERLOCK_API ReflectionProbe : public Behaviour
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;

	struct Volume
	{
		DirectX::XMFLOAT3 boxMin;    // 투영 상자 (월드)
		DirectX::XMFLOAT3 boxMax;
		DirectX::XMFLOAT3 capture;   // 찍는 자리 (월드) = 오브젝트 위치
		float blendDistance;         // [0, 10] 로 자른 값
		float intensity;             // [0, 4] 로 자른 값
	};
	// 렌더러 (b0 프로브 목록) 와 에디터 (상자 그리기) 가 같이 씀. 크기는 축마다 [0.1, 500] m 로 자름.
	Volume ComputeVolume(const GameObject& owner) const;

	DirectX::XMFLOAT3 boxSize = { 10.0f, 4.0f, 10.0f };   // 투영 상자 크기 (m)
	DirectX::XMFLOAT3 boxOffset = { 0.0f, 0.0f, 0.0f };   // 상자 중심 − 오브젝트 위치 (m)
	float blendDistance = 1.0f;                           // 상자 밖 가중치가 0 이 되는 거리 (m). [0, 10]
	float intensity = 1.0f;                               // 프로브 색 배율 (하늘 몫에는 안 곱함). [0, 4]

	// 저장하지 않는 값: 인스펙터의 Recapture 버튼이 1 씩 올림. 렌더러가 지난 값과 다르면 다시 찍음.
	uint32_t captureRequest = 0;
};
