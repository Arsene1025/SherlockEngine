# 웅덩이 물 (SSR + 높이장 파동) 검증·측정 원자료 (2026-12-09)

기록 문서: docs/features/puddle-water/puddle-water-record.html · 계획: docs/features/puddle-water/puddle-water-plan.html

테스트 맵은 Projects/SherlockTestScenes/Assets/Scenes/PuddleWater.json (생성기 Scripts/Tests/make_puddle_water_test_scene.py). 스크립트는 Git Bash 에서 저장소 루트를 기준으로 돌림. 스크린샷 PNG 는 저장소에 넣지 않음 (스크립트로 다시 찍음). 씬 뷰는 1280×720 창에서 (232,71) 부터 732×445.

- `shots.sh <exe 폴더> <출력 폴더> [플래그…]`: 기존 씬 회귀 스크린샷 24 장. `cmp.py <기준 폴더> <비교 폴더>`: 같은 이름 PNG 의 씬 뷰 영역 비교 (바뀐 픽셀 수, 채널 최대 차이). 작업 전 빌드 (c780107) 와 최종 코드 비교 → `regression_after.txt`.
- `ssr_check.py <출력 폴더> [exe] [플래그…]`: SSR 반사 위치 (표지 기둥 꼭대기의 거울상 끝을 투영한 줄과 비교) · 반사 세기 ((켬 − 끔) ÷ 기둥 색을 Schlick F 와 비교). PuddleWater.json 의 임시 사본 PuddleWaterSsrCheck.json (물결·파동 끔, 웅덩이 1, 캐릭터 치움, 톤 매핑 끔, 노출 0.15, IBL 0) 을 만들었다가 지움 → `ssr_check.txt`.
- `checks.sh <출력 폴더>` + `checks_cmp.py <출력 폴더>`: D3D11 vs D3D12 (SSR·파동), 재현성 (frame 120), 대상 밖 픽셀 (디버그 뷰 24 의 G = 0, R = 0 에서 SSR 켬/끔 차이), 포워드 SSR 켬/끔, D3D12 GBV 네 번 (로그의 오류 줄 수를 출력) → `checks.txt`.
- `waves.sh <출력 폴더>`: 펄스 (2 mm, 열린 물 −2.7, −6.3) 를 6 m 위에서 디버그 뷰 25 로, 걸음 30·60·90, 반감기 1·5 초, 벽 근처 펄스 걸음 80, 보정용 디버그 뷰 11.
  - `wave_measure.py <폴더> p30 p60 p90 p60_hl1 p60_hl5`: px/m 보정, 링 중심 (같은 반지름 안 분산 최소), 음·양 봉우리 반지름과 높이 → `waves.txt`.
  - `wave_ref.py`: 같은 식·같은 펄스의 CPU (numpy) 기준 시뮬레이션. `wave_cmp.py <폴더>`: 걸음 60 의 반지름 방향 단면을 GPU·CPU 로 나란히 → `waves.txt` 뒷부분.
- `stability.sh <출력 폴더>`: Release, 격자 8 m·1024², 속력 상한, 반감기 5 초, 시험용 발 circle, 걸음 600·6000·18000·36000 의 디버그 뷰 25 포화 픽셀 수. 임시 사본 PuddleWaterStability.json 을 만들었다가 지움 → `stability.txt`.
- `timing.sh <출력 파일> [플래그…]`: Release·D3D12 GPU 시간. 창 크기 둘 (engine.ini 를 바꿨다가 되돌림), hd 는 시점 셋 (main·low·top) × off/ssr/ssr96/wave × 3 회 → `timings.txt` (gpu: 구간만). off 에서도 파동은 돎 (테스트 맵에 WaterInteractor 가 있음).
- `timing_wave.sh <출력 파일>`: 파동 걸음 1 개 (--rain-wave-step=1) · 4 개 (--frame-dt=1/15) × 3 회 → `timings_wave.txt`.

캐릭터 발 높이·접촉 로그 (기록 5.6) 는 RendererRainWaves.cpp 에 임시 로그 줄을 넣어 찍고 뺐으므로 스크립트가 없음.
