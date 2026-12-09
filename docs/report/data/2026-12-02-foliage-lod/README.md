# 먼 풀 카드 LOD — 전후 측정 원자료 (2026-12-02)

보고서: `docs/report/foliage-lod-before-after.html`. 계획: `docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html`.

## 빌드·변형

| 이름 | 빌드 (`x64/`, git 무시) | 플래그 | 뜻 |
|---|---|---|---|
| `before` | `ReleaseBefore` (커밋 de3badb) | — | 이 작업 전 |
| `off` | `Release` (최종 소스) | `--mesh-lod=0` | 씬의 LOD 연결을 무시 (Before 와 화면 0~1 px) |
| `hard` | `Release` | `--lod-fade=0` | 1단계: `farDistance`(15 m)에서 카드로 바로 바꿈 |
| `fade` | `Release` | (기본) | 2단계: 14~16 m 에서 디더 크로스페이드 |

모두 Release x64, 씬 `InstancingFoliage.json`, 씬 파일의 기본 카메라, 에디터 창 1280×720(씬 뷰 732×445), vsync 끔, 디퍼드, 인스턴싱 켬, GPU 컬링 끔.
홀수 라운드 D3D11, 짝수 라운드 D3D12, 라운드마다 변형 순서를 돌림. 블루스크린(2026-12-02 두 번) 때문에 긴 반복 대신 짧은 라운드로 나눠 한 줄씩 바로 씀.

## 파일 (최종 결과)

| 파일 | 내용 |
|---|---|
| `S-steady.csv` | **보고서의 주 결과.** 6 라운드 × 변형 셋(off·hard·fade). 실행 하나 = 1500 프레임, 마지막 1200 프레임의 Profiler 구간 평균(ms)과 같은 창의 실제 시계 프레임 간격 `frame`(ms, FPS = 1000 / frame). `steady.sh` |
| `B4-sections.csv`, `B4-fps.csv` | Before 를 넣은 비교. 4 라운드 × 변형 넷. 구간 = 200 프레임 실행의 마지막 120 프레임 평균, FPS = (800 프레임 실행의 종료 시각 − 200 프레임 실행의 종료 시각) / 600. `bench4.sh`. 측정 빌드는 `lodFarPasses` 앞 소스 (`S2mid` 와 같음). off ≈ before 확인용 |
| `stats.py` | 요약: 변형별 평균과 같은 라운드 짝 차이의 평균 ± 표준오차. `python stats.py S-steady.csv`, `python stats.py B4-sections.csv B4-fps.csv` |

## 파일 (중간 소스 — 보고서 8절 "구현 중 측정")

| 파일 | 소스 |
|---|---|
| `S1sort-sections.csv`, `S1sort-fps.csv`, `bench-s1sort.sh` | 1단계 첫 구현: `m_farItems` 를 `m_drawList` 와 같은 비교 함수로 정렬. 변형 before·off·on, 4 라운드 |
| `S2pre-sections.csv`, `S2pre-fps.csv` | 2단계 첫 빌드: 정렬을 없애고 먼 항목을 가까운 항목 순서대로 냄. LOD 판정이 `mine`(패스 몫) 검사보다 앞이라 디퍼드의 포워드 패스도 풀 1만 개의 거리·프러스텀을 다시 셈. 3 라운드 |
| `S2mid-steady.csv` | 위를 고친 빌드 (몫이 아닌 항목은 `lodLead` 만 거리를 봄, 먼 항목 컬링을 지연). 그래도 포워드 패스가 리드 항목 7천 개의 거리를 잼. 6 라운드, `steady.sh` |

최종 소스는 여기에 `DrawItem::lodFarPasses`(먼 항목이 들어가는 패스 비트)를 더해 몫이 없는 패스는 거리를 재지 않음.
임시 `ProfileScope` 로 `DrawItems` 를 나눠 잰 값 (D3D11, 800 프레임 평균 2회, 패스당): G-buffer 루프 off 0.145 → fade 0.212 ms,
포워드 루프 off 0.010 → `S2mid` 0.105 → 최종 0.019 ms. `PrepareInstanceRuns` 0.013 → 0.017, 이어 붙이기 0.002, 그리기 0.003 → 0.004.
