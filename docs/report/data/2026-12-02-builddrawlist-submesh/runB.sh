#!/bin/bash
# B: 한 번 더 호출. 60 라운드 × 모드 6 개 (라운드마다 순서를 돌림), 홀수 라운드 d3d11 / 짝수 d3d12.
# 한 줄 = 실행 한 번의 Profiler cpu:BuildDrawList 평균 (마지막 120 프레임)
cd C:/Users/User/Desktop/SherlockEngine
L=x64/Release/Logs/SherlockEngine.log
OUT="$1"
echo "round,backend,mode,bdl_avg120,renderer_render_avg120" > "$OUT"
for r in $(seq 1 60); do
  if [ $((r % 2)) -eq 1 ]; then b=d3d11; else b=d3d12; fi
  for k in 0 1 2 3 4 5; do
    m=$(( (r + k) % 6 ))
    SUB_DOUBLE=$m ./x64/Release/SherlockEditor.exe --project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock --scene=InstancingFoliage.json --exit-after=200 --avg-frames=120 --backend=$b >/dev/null 2>&1
    line=$(grep -a '구간 평균' $L | tail -1)
    bdl=$(echo "$line" | grep -o "cpu:BuildDrawList=[0-9.]*" | cut -d= -f2)
    rr=$(echo "$line" | grep -o "cpu:Renderer::Render=[0-9.]*" | cut -d= -f2)
    echo "$r,$b,$m,$bdl,$rr" >> "$OUT"
  done
done
echo done
