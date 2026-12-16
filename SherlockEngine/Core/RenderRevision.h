#pragma once
#include "Core/EngineApi.h"   // SHERLOCK_API
#include <cstdint>

// 렌더러가 프레임 사이에 들고 있는 그리기 목록(Renderer::BuildDrawList 의 캐시)이
// "무엇이 바뀌었는지" 알기 위한 번호 둘.
// docs/features/draw-list-cache/draw-list-cache-plan.html 4.2·4.3.
//
//   Transform 번호  Transform 의 값을 바꾸는 함수가 호출될 때마다
//                   새 번호를 받아 그 Transform 에 적음 (Transform::GetStamp).
//                   전역에서 받는 이유 — 복사 대입은 설정 함수를 거치지 않지만 원본의 번호를 가져오므로,
//                   렌더러가 들고 있던 이 오브젝트의 옛 번호와 반드시 다름.
//   구조 번호       그리기 항목의 모양(PSO·재질·메시·정렬 순서)이 바뀔 수 있는 변경이 이 번호를 올림.
//                   대상: 오브젝트 추가·삭제, 부모·형제 순서, 메시·재질 교체,
//                   컴포넌트 추가·삭제, 오브젝트 ID 변경, 메시 LOD 연결 (Scene·GameObject 의 해당 함수가 부름).
//                   렌더러는 이 값이 바뀐 프레임에 목록을 전부 다시 만듦.
//                   메시 데이터 자체는 씬에 넣은 뒤 바뀌지 않으므로 번호를 올리는 호출이 없음.
//
// 스레드: 모델을 백그라운드에서 읽는 동안 Transform 이 만들어질 수 있어 원자 연산으로 셈
// (프레임당 수백~수천 번이라 비용은 작음).
namespace RenderRevision
{
	SHERLOCK_API uint64_t NextTransformStamp();
	SHERLOCK_API void BumpStructure();
	SHERLOCK_API uint64_t GetStructure();
}
