# BuildDrawList CPU 줄이기 — 전후 측정 원자료 (2026-12-02)

보고서: `docs/report/builddrawlist-cpu-before-after.html`. 앞선 서브메시 구간 측정은 `../2026-12-02-builddrawlist-submesh/`.

## 빌드

| 폴더 (`x64/`, git 무시) | 소스 |
|---|---|
| `ReleaseBefore` | 이 작업 전 (커밋 7926aea + 재질 `castShadows` 변경) |
| `ReleaseStage1` | 1단계만 — `GetOrCreateGpuMaterial` 이 `uploadedFrame == m_frameNumber` 면 바로 돌려줌 |
| `ReleaseStage2` | 최종 — 1단계 + `MotionTable` |
| `ReleaseNoMotion` | 최종에서 `m_motionTable.Exchange(...)` 를 `false` 로 바꾼 변형 (속도 버퍼 표 비용 측정용, 화면 결과는 다름) |

모두 Release x64, 에디터 창 1280×720, vsync 끔, 인스턴싱 켬, GPU 컬링 끔, 씬 파일의 기본 카메라.

## 파일

| 파일 | 내용 |
|---|---|
| `M1-sections.csv` | 구간 평균. 라운드(25) × 씬 3 × 빌드 3. 한 줄 = 실행 한 번(200 프레임 뒤 종료)의 Profiler 마지막 120 프레임 평균(ms). 홀수 라운드 D3D11, 짝수 D3D12, 라운드마다 빌드 순서를 돌림. `bench.sh` 로 만듦 (60 라운드 계획, 26 라운드째 블루스크린으로 멈춤) |
| `M2-fps.csv` | FPS. 6 라운드 × 씬 2 × 빌드 3. 프레임 간격 = (800 프레임 종료 시각 − 200 프레임 종료 시각) / 600. `fps.sh` |
| `ABL-ablation.csv` | 속도 버퍼 표 비용. Stage1·Stage2·NoMotion, 씬 2. 5 라운드 + 6 라운드 일부(두 번째 블루스크린). `bdl` = `cpu:BuildDrawList`, `rr` = `cpu:Renderer::Render`. `ablation.sh` |
| `verify-motion-equivalence.patch` | 2단계 비트 대조용 임시 코드 (옛 `unordered_map` 두 벌을 같은 프로세스에서 나란히 돌려 hit·`prevWorld`·팔레트 위치/개수/내용을 비교, 10 프레임마다 `[MVERIFY]` 로그). 최종 소스 기준 |
| `shots.sh`, `motion-shots.sh`, `cmp.py` | 스크린샷 비교. `cmp.py` 는 씬 뷰 (233,72)-(963,515) 에서 전체 화면 x 270~300 띠를 빼고 다른 픽셀 수를 셈 |

## 결과 요약 (짝지은 차이 평균 ± 표준오차, ms)

| | InstancingFoliage (11,030) | Instancing (4,097) | MasterChiefWalk (360) |
|---|---|---|---|
| `BuildDrawList` Before → 2단계 | 2.300 → 1.737 (−0.563 ± 0.042) | 0.687 → 0.425 (−0.261 ± 0.022) | 0.149 → 0.105 (−0.044 ± 0.022) |
| 1단계 효과 | −0.164 ± 0.059 | −0.093 ± 0.022 | −0.016 ± 0.010 |
| 2단계 효과 | −0.399 ± 0.058 | −0.169 ± 0.012 | −0.028 ± 0.013 |
| 프레임 간격 (M2) Before → 2단계 | 변화 없음 (+0.048 ± 0.044) | 1.681 → 1.451 (−0.231 ± 0.030) | — |
| 옛 해시맵 / 새 표 비용 (ABL, 5 라운드) | 0.758 / 0.394 | 0.215 / 0.061 | — |

## 비트 대조 (2단계)

시나리오 10개, 오브젝트 대조 3,783,105 건, hit 3,760,363, 팔레트 대조 8,716, **불일치 0**. 시나리오와 숫자는 보고서 7-1.

## 한계

- 측정 중 블루스크린 두 번(12:16, 12:24, 둘 다 버그체크 0x1E). 그래서 M1 은 25 라운드, ABL 은 5 라운드만 씀.
- M1 은 실행 초반 창(80~200 프레임)이라 앞 보고서의 800 프레임 실행 값보다 큼. 빌드끼리는 같은 창으로 비교함.
- ABL 은 첫 재부팅 뒤라 절대값이 M1 보다 작음(원인 미확인). 짝 차이만 씀.
