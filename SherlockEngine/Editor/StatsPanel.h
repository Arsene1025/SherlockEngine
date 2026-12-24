#pragma once

class Engine;

// Stats 패널의 성능 부분: 병목 판정, 프레임 그래프, CPU·GPU 구간 트리, 파이프라인 통계, 렌더 타깃 메모리.
//
// 구간 값은 표시 주기(기본 1초)마다 갱신함. 평균은 "주기 안의 모든 프레임" 기준이라 가끔만 도는 구간은 평균이 작고 최대가 큼.
// 주기 동안 한 번도 돌지 않은 구간은 표에서 사라짐. 이름이 같은 구간도 부모가 다르면 (메인 뷰와 미리보기의 GBuffer) 따로 셈.
// GPU 구간은 앞뒤 작업과 겹쳐 실행될 수 있어 잘게 나눈 값일수록 대략의 값임.
namespace StatsPanel
{
	void DrawSummary(Engine& engine);   // 맨 위에 늘 보이는 부분. 프레임마다 한 번 (표본도 여기서 모음)
	void DrawDetails(Engine& engine);   // 접을 수 있는 표들
	void SkipLoading();                 // 씬을 읽은 뒤 부름. 로딩과 직후 몇 프레임을 그래프·1% low·평균·끊김 고정에서 뺌
	void LogSnapshot(Engine& engine);   // 자동 검증: 지금 값을 로그에 씀
}
