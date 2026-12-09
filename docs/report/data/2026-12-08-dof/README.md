# 피사계 심도(DOF) 검증·측정 원자료 (2026-12-08)

기록 문서: docs/features/dof/dof-record.html · 계획: docs/features/dof/dof-plan.html

- `shots.sh <exe 폴더> <출력 폴더> [플래그…]`: 기존 씬 회귀 스크린샷 19 장 (백엔드를 이름 앞머리 d12·fwd·d11 대로 명시).
- `cmp.py <기준 폴더> <비교 폴더>`: 같은 이름 PNG 의 씬 뷰 영역 (233,72)-(963,515) 비교 (바뀐 픽셀 수, 채널 최대 차이). x 270~300 은 가림.
- `regression.txt`: before (작업 전 HEAD e58697d) · after · after2 · after3 · head2 비교 결과와 해석.
- `dshots.sh <출력 폴더>`: 테스트 맵 DepthOfField.json 의 설정별 스크린샷 (수동·끔·화면 지점 p8/p2·오브젝트·맞추기, D3D11·D3D12). `ONLY="이름 …"` 으로 일부만. 로그의 dof 줄 → `dshots.txt`.
- `coc.py <png> [N] [초점] [화각] [높이] [상한@720]`: 디버그 뷰 23 에서 눈금 기둥 반경을 읽어 식과 비교 → `coc.txt`.
- `converge.sh <출력 폴더>`: 초점 이동 (화면 지점, 빠르기 8) 을 --exit-after 별로 → `converge.txt`.
- `extra.sh`: TAA 40·41 프레임, 카메라 미리보기, D3D12 GBV. `extra2.sh`: ID 로 찾는 오브젝트 초점, 포워드 CoC, 단계 썸네일, DOF + 블룸(+블러·모션 블러) 임시 사본 씬, 저장 왕복.
- `checks.txt`: 결정성·백엔드·초점면·평탄한 면·보케·TAA·미리보기·GBV·맞추기 숫자.
- `timing.sh <출력 파일> [플래그…]`: Release·D3D12, 창 크기 셋 (engine.ini 를 바꿨다가 되돌림) × off/focus/blur × 3 회 → `timings.txt` (gpu: 구간만).
- 스크린샷 PNG 는 저장소에 넣지 않음 (스크립트로 다시 찍음).
