#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API (엔진 DLL 내보내기)
#include "Scene/Behaviour.h"

// 검 궤적 (weapon trail).
// 칼날의 두 점 — 밑동 start 와 끝 end (소유 오브젝트의 로컬 위치) — 이 프레임마다 지나간 자리를 이어
// 면을 만들고, 그 면에 셰이더로 만든 연기 줄무늬를 그림.
// 이 컴포넌트는 값만 들고 있고 기록·보간·그리기는 렌더러가 함
// (Renderer::CollectTrail → UpdateTrails → DrawTrails, Graphics/RendererTrails.cpp,
// docs/features/sword-trail/sword-trail-plan.html).
//
// 편집 모드에서도 돎 (Update 를 쓰지 않음 — 기즈모로 끌면 궤적이 생김).
// 궤적은 월드 공간에 남으므로 오브젝트가 멈춰도 이미 생긴 면은 lifetime 동안 그 자리에서 사라짐.
// emitting 을 끄면 새 단면을 넣지 않고(띠가 칼날에서 떨어짐), 다시 켜면 앞 띠와 잇지 않고 새 띠를 시작함 —
// 공격 동작 구간에만 켜는 용도. 컴포넌트를 끄면(enabled) 남은 궤적까지 바로 지움.
//
// 색은 HDR: color × intensity × (1 + headGlow) 가 1 을 넘으면 블룸에 걸림.
// blendMode 0 = 가산, 1 = 알파 (프리멀티플라이드, 궤적 안은 정렬하지 않음 — 옅은 연기라 겹침 순서 오차가 잘 안 보임).
class SHERLOCK_API TrailRenderer : public Behaviour
{
public:
	const char* GetTypeName() const override;
	void Reflect(PropertyVisitor& visitor) override;

	static constexpr int kMaxSectionsLimit = 4096;   // 렌더러가 maxSections 를 [2, 이 값] 으로 자름

	DirectX::XMFLOAT3 start = DirectX::XMFLOAT3(0.0f, 0.3f, 0.0f);   // 칼날 밑동 (로컬)
	DirectX::XMFLOAT3 end = DirectX::XMFLOAT3(0.0f, 1.3f, 0.0f);     // 칼날 끝 (로컬)
	bool emitting = true;           // 새 단면을 기록하는가. 꺼짐 → 켜짐이면 새 띠
	float lifetime = 0.35f;         // 단면 수명 (초)
	float minDistance = 0.005f;     // 칼끝·밑동이 이보다 덜 움직였으면 단면을 넣지 않음 (m)
	float subdivLength = 0.03f;     // 기록 사이를 곡선으로 메울 때 중간 단면 사이 거리의 상한 (m). 클수록 각짐
	int maxSections = 512;          // 보간한 뒤 단면 상한 (GPU 버퍼 크기). 넘으면 오래된 것부터 버림
	float breakDistance = 2.0f;     // 한 프레임에 이보다 멀리 뛰면 순간이동으로 보고 띠를 끊음 (m)
	DirectX::XMFLOAT3 color = DirectX::XMFLOAT3(0.85f, 0.93f, 1.0f);   // 선형 RGB
	float intensity = 1.2f;         // 색 배율 (HDR)
	float opacity = 0.7f;           // 불투명도 배율 (0..1). 가산 모드에서는 밝기 배율
	int blendMode = 1;              // 0 가산, 1 알파
	float headGlow = 2.5f;          // 칼날 쪽(새 부분) 밝기 더하기. 0 = 끔
	float streaks = 28.0f;          // 칼날 방향 줄무늬 수 (노이즈 주파수)
	float erosion = 0.85f;          // 나이에 따른 침식 세기 (0 = 깎이지 않고 페이드만, 1 = 수명 끝에서 다 깎임)
	DirectX::XMFLOAT3 drift = DirectX::XMFLOAT3(0.0f, 0.25f, 0.0f);   // 표류 속도 (m/s, 월드). 오래된 면일수록 이만큼 밀림
	float softness = 0.1f;          // 불투명 표면과 만나는 곳을 흐리게 하는 거리 (m). 0 = 끔
};
