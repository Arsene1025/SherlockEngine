# 캐릭터 재질 5단계 선택 과제 검증·측정 원자료 (2026-12-08)

기록 문서: docs/features/character-materials/character-materials-stage5-record.html

- `shots.sh <exe 폴더> <출력 폴더> [플래그…]`: 기존 씬 회귀 스크린샷 19 장. 파일 이름 앞머리 d11·d12·fwd 는 장면 종류이고, 백엔드는 engine.ini 기본값 D3D11 이다. D3D12 는 `--backend=d3d12` 를 더한다 (뒤에 붙은 플래그가 이김).
- `cshots.sh <출력 폴더> [플래그…]`: 테스트 맵 CharacterMaterials.json 의 열한 시점(후속 작업에서 HairScatter 를 더함)을 `--cam-look` 으로 찍음. `ONLY="Face Plates"` 로 일부만, `EXE=` 로 Release 실행 파일.
- `cshots_scene.sh`: 같은 시점을 `SCENE=` 의 다른 씬 (임시 사본) 으로 찍음.
- `cmp.py <기준 폴더> <비교 폴더>`: 같은 이름 PNG 의 씬 뷰 영역 픽셀 비교 (바뀐 픽셀 수, 채널 최대 차이).
- `timing.sh <이름> [플래그…]`: Release, Sponza·Face 를 3 회, `--exit-after=300 --avg-frames=200` 구간 평균을 `timings.txt` 에 덧붙임. `base` = 작업 전 Release (e217635), `s5final` = 작업 후.
- `rect_timing.sh`: 블러 사각형 켬·끔, D3D11·D3D12, Face·Overview·Eyes 시점 → `rect_timings.txt`.
- `hair_timings.txt` (D3D11) · `hair_timings12.txt` (D3D12): Face 시점, 머리카락 포워드·디퍼드, Kajiya-Kay·Marschner (Celeste 머리카락 재질을 임시로 바꾼 씬), `kk_def_t0` = 투과 끔.
- `trans_timings.txt`: 투과 켬·끔, D3D11·D3D12, Face·Plates 시점.
- `rect_timings_big.txt`: 후속 작업. 창을 6400×3600 으로 키워 씬 뷰 4576×1146(약 524만 픽셀, 높이는 1146 에서 멈춤)에서 블러 사각형 켬·끔, D3D12·D3D11, Face·Overview·Eyes 를 3 회. 줄 형식은 `rect_timing.sh` 출력과 같음 (`engine.ini` 의 width·height 를 바꿔 돌린 뒤 되돌림).
- D3D11 의 시간은 같은 조건에서도 실행마다 두 값 사이를 오감 (디퍼드 라이팅 약 0.08 / 0.12 ms). 비교는 D3D12 값을 씀.
