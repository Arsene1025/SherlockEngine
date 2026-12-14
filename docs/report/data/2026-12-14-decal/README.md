# 2026-12-14 디퍼드 데칼 측정·검증 원자료

기록 문서: `docs/features/decal/decal-record.html`

| 파일 | 내용 |
|---|---|
| `shoot.sh` | 에디터를 고정 배치(`run/imgui.canonical.ini`)로 띄워 한 장 찍기. `EA=` 로 종료 프레임 |
| `cmp.py` | 두 스크린샷의 씬 뷰 영역 비교 (다른 픽셀 수, 최대 차이) |
| `costscenes.py` | 비용 측정용 임시 씬 9 개 만들기 (측정 뒤 지움) |
| `flicker.py` | D 시점 연속 9 프레임 깜빡임 지표 |
| `results.txt` | 비용 구간 평균 원문, 그린 데칼 수, 깜빡임 결과 |

SampleGrad 비교는 `Shaders/Decal.hlsli` 의 기본색 표본을 잠시 `SampleGrad(decalSampler, d.uv, ddx(d.uv), ddy(d.uv))` 로 바꾼 Debug 실행(런타임 셰이더 컴파일)이며, 측정 뒤 되돌렸습니다.
