# 그리기 목록 캐시 측정 원자료 (2026-12-02)

보고서: `docs/report/draw-list-cache-before-after.html`, 계획: `docs/features/draw-list-cache/draw-list-cache-plan.html`.

| 파일 | 내용 |
|---|---|
| `bench.sh` | 본 측정. 변형 셋(head = 커밋 ca55476 을 따로 꺼내 빌드, off = `--draw-list-cache=0`, on = 기본) × 씬 셋(InstancingFoliage 편집 모드, InstancingFoliageMoving1·Moving10 재생) × 6 라운드(홀수 D3D11, 짝수 D3D12). 실행마다 `--exit-after=2500 --avg-frames=2000`. |
| `bench.csv` | 위 결과 54 줄. 열: Profiler 구간 평균(ms), `frame` = 같은 2000 프레임 창의 실제 시계 프레임 간격(ms), `touched` = 마지막 프레임에 다시 계산한 칸 수(on 만). |
| `stats.py` | `python stats.py bench.csv` — 씬별 평균과 같은 라운드 짝 차이 평균 ± 표준오차. |
| `rebuild-record.csv` | 칸 정보를 기록하면서 다시 만드는 프레임의 비용. 임시 환경 변수 `DRAWCACHE_FORCE_REBUILD` 로 캐시를 켠 채 매 프레임 다시 만들게 한 빌드(forced)와 off 를 InstancingFoliage 편집 모드에서 4 라운드. 임시 코드는 측정 뒤 지웠음. |

- head 빌드는 `git worktree add --detach <임시 폴더> ca55476` 에 `vcpkg_installed` 를 정션으로 잇고 Release 로 빌드했습니다. 그 작업 트리의 `Projects/SherlockTestScenes` 스크립트 DLL 도 그 헤더(API 2)로 빌드하고, 움직이는 씬 두 파일만 복사해 썼습니다. 측정 뒤 작업 트리는 지웠습니다.
- 첫 시도의 head·InstancingFoliage 실행 하나가 값 없이 끝나(그 프로젝트 폴더의 첫 실행) 그 라운드를 버리고 처음부터 다시 쟀습니다.
- 같은 세션 안에서도 off 의 `BuildDrawList` 가 1.46 ms(rebuild-record) ~ 1.69 ms(bench) 로 실행 묶음마다 다릅니다. 변형 사이 비교는 같은 라운드 짝으로만 합니다.
