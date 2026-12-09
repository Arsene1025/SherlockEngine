#!/bin/bash
# 그리기 목록 캐시 측정 (docs/features/draw-list-cache/draw-list-cache-plan.html). 변형 셋:
#   head = 커밋 ca55476 (이 기능 전) 을 따로 꺼내 빌드한 Release 에디터 ($HEAD_DIR) — 그 프로젝트 폴더의 스크립트 DLL 도 그 헤더로 빌드
#   off  = 이번 Release 에디터 --draw-list-cache=0 (매 프레임 전부 다시 만듦)
#   on   = 이번 Release 에디터 (기본: 캐시 켬)
# 씬 셋: InstancingFoliage (편집 모드, 아무것도 안 움직임), InstancingFoliageMoving1 / Moving10 (재생 --play=1, 오브젝트 1 % / 10 % 가 회전).
# 실행 하나 = --exit-after=2500 --avg-frames=2000: 마지막 2000 프레임의 Profiler 구간 평균과 같은 창의 실제 시계 프레임 간격 frame=.
# 홀수 라운드 d3d11, 짝수 라운드 d3d12. 라운드마다 변형 순서를 돌림. 에디터 1280×720, vsync 끔, 기본 카메라.
# 사용: bench.sh <CSV> <첫 라운드> <끝 라운드>  — 블루스크린 뒤 이어 돌릴 수 있게 라운드 범위를 받고, 한 줄씩 바로 씀.
cd C:/Users/User/Desktop/SherlockEngine
OUT="$1"; R0="${2:-1}"; R1="${3:-6}"
HEAD_DIR="${HEAD_DIR:?HEAD_DIR 에 커밋 ca55476 을 빌드한 폴더를 줄 것 (README 참고)}"
SCENES=(InstancingFoliage InstancingFoliageMoving1 InstancingFoliageMoving10)
VARS=(head off on)
KEYS="cpu:Update cpu:GUI cpu:Engine::Render cpu:BuildDrawList cpu:Present gpu:Frame frame"
[ -f "$OUT" ] || echo "round,backend,scene,variant,$(echo $KEYS | tr ' ' ','),touched" > "$OUT"
LOG=$(mktemp)
for r in $(seq $R0 $R1); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for s in "${SCENES[@]}"; do
    play=""; [ "$s" != "InstancingFoliage" ] && play="--play=1"
    for k in 0 1 2; do
      v=${VARS[$(( (r + k) % 3 ))]}
      case $v in
        head) exe="$HEAD_DIR/x64/Release/SherlockEditor.exe"; proj="$HEAD_DIR/Projects/SherlockTestScenes/SherlockTestScenes.sherlock"; a="";;
        off)  exe="x64/Release/SherlockEditor.exe"; proj="Projects/SherlockTestScenes/SherlockTestScenes.sherlock"; a="--draw-list-cache=0";;
        on)   exe="x64/Release/SherlockEditor.exe"; proj="Projects/SherlockTestScenes/SherlockTestScenes.sherlock"; a="";;
      esac
      "$exe" --project="$proj" --scene=$s.json $play --exit-after=2500 --avg-frames=2000 --backend=$be $a > "$LOG" 2>&1
      line=$(grep -a '구간 평균' "$LOG" | tail -1); vals=""
      for key in $KEYS; do vals="$vals,$(echo "$line" | grep -o " $key=[0-9.]*" | head -1 | cut -d= -f2)"; done
      touched=$(grep -a -o 'drawListTouched=[0-9]*' "$LOG" | tail -1 | cut -d= -f2)
      echo "$r,$be,$s,$v$vals,$touched" >> "$OUT"
    done
  done
done
rm -f "$LOG"
echo "bench-done $R0..$R1"
