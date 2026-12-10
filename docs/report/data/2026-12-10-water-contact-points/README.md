# WaterInteractor 접촉점 목록 검증 원자료 (2026-12-10)

기록 문서: docs/features/water-contact-points/water-contact-points-record.html · 계획: docs/features/water-contact-points/water-contact-points-plan.html

테스트 맵은 Projects/SherlockTestScenes/Assets/Scenes/PuddleWater.json (Celeste 는 생성기 Scripts/Tests/make_puddle_water_test_scene.py --add-celeste 로 덧붙임). 스크립트는 Git Bash 에서 돌리고, 실행 파일은 기본 x64/Debug/SherlockEditor.exe (환경 변수 EXE 로 바꿈). 스크린샷 PNG 는 저장소에 넣지 않음 (스크립트로 다시 찍음). 씬 뷰는 1280×720 창에서 (233,72)-(963,515). 로그의 오류 줄은 엔진 접두어 `[실패]` 로 셈.

- `regress.sh <출력 폴더> [씬]` + `cmp.py <기준 폴더> <비교 폴더>`: 기존 캐릭터(MasterChief, 접촉점 없음) 회귀 네 장 (편집 main, 재생 90 프레임 main·위에서 디버그 뷰 25·MasterChief 가까이). 작업 전 빌드 (01c8143) 와 최종 코드를, 커밋된 맵의 임시 사본 (`git show HEAD:…/PuddleWater.json > PuddleWaterBefore.json`, 끝나고 지움) 으로 비교 → `regress.txt` (기록 5.1).
- `feet_check.py <출력 폴더>`: 임시 사본 다섯 개 (map·names·points·offset·missing) 로 240 프레임 재생, 발마다 위치·높이·접촉·디딤·속력을 비교 → `feet_check.txt`, Celeste 발볼·발목 높이 `celeste_heights.csv` (기록 5.2·5.3). **RendererRainWaves.cpp 의 PrepareRainWaves 에 임시 로그 줄 `WCPLOG` 를 넣은 빌드에서만 돎** (최종 코드에서는 뺌). 넣었던 줄 (m_waveFeetDebug.push_back 바로 뒤):
  `Log::Info("WCPLOG f=%llu obj=%llu slot=%u p=%.6f,%.6f,%.6f h=%.6f c=%d land=%d v=%.4f r=%.3f", …)` — 값은 차례로 파동 프레임 번호, 오브젝트 ID, 슬롯, 발 위치, 오브젝트 기준 높이, 접촉, 막 디딤, 발 속력, 반지름.
- `ui_check.py <출력 폴더>`: 에디터 쪽 — Celeste·MasterChief 고르기 (편집·재생), 없는 조인트가 든 임시 사본의 missing 표시, `--save` 저장 왕복, WaterInteractor 끄기 → `--undo=1` → `--save-after` → `ui_check.txt` (기록 5.4). 인스펙터는 `--inspector-scroll=max` 로 맨 아래를 보임.
- `shots.sh <출력 폴더>`: 기록 그림 (재생 60·84·112 프레임, Celeste 앞과 위 디버그 뷰 25) 과 D3D11·D3D12 재생 90 프레임, D3D12 GPU 기반 검증 재생 60 프레임 → `shots.txt` (기록 그림 1, 5.5).
- `celeste_swap.sh <출력 폴더>`: Celeste 모델 교체 (Nereides-Engine 판) 전후 CharacterMaterials.json 편집 모드 두 시점. 교체 전 파일로 한 번, 교체 후 한 번 찍고 cmp.py 로 비교 (기록 4.5, 결과 0 px).

기록 그림 셋 (docs/images/2026-12-10-water-contact-*.png) 은 shots.sh 의 front_84·top_112, ui_check.py 의 ui_missing·ui_chief 를 잘라 붙인 것.
