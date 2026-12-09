# 캐릭터 재질 검증·측정 원자료 (2026-12-07)

기록 문서: docs/features/character-materials/character-materials-record.html

- `cshots.sh <출력 폴더> [플래그…]`: 테스트 맵 CharacterMaterials.json 의 일곱 시점을 `--cam-look` 으로 찍음. `ONLY="Face HairCards"` 로 일부만, `EXE=` 로 Release 실행 파일.
- `shots.sh <exe 폴더> <출력 폴더> [플래그…]`: 기존 씬 회귀 스크린샷 19 장 (파일 이름 앞머리 d11·d12·fwd 는 장면 종류이고, 백엔드는 engine.ini 기본값 D3D11 — D3D12 는 `--backend=d3d12` 를 더함).
- `cmp.py <기준 폴더> <비교 폴더>`: 같은 이름 PNG 의 씬 뷰 영역 픽셀 비교 (바뀐 픽셀 수, 채널 최대 차이).
- `timings.csv`: `--exit-after=300 --avg-frames=200` 구간 평균 (ms), 설정마다 3 회. Debug 는 a40765c 빌드와 작업 후 빌드를 장면마다 번갈아 실행 (a40765c 빌드는 `git archive a40765c SherlockEngine/Shaders SherlockEngine/Assets` 로 만든 임시 엔진 루트를 프로젝트 파일 `engineRoot` 로 가리켜 옛 셰이더로 돌림). Release 는 작업 후만 (작업 전 Release 빌드 없음). Celeste 는 맵을 합치기 전 얼굴 장면 (같은 시점·조명).
