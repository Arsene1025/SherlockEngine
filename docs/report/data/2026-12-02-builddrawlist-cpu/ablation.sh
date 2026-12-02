#!/bin/bash
# 추가 측정: 2단계 / 1단계 / 속도 표 뺀 변형(NoMotion, 1단계 재질 변경 포함) — InstancingFoliage·Instancing, 16 라운드 (5 라운드 뒤 블루스크린으로 멈춤)
cd C:/Users/User/Desktop/SherlockEngine
OUT="$1"; P="--project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock"
BUILDS=(ReleaseStage1 ReleaseStage2 ReleaseNoMotion)
echo "round,backend,scene,build,bdl,rr" > "$OUT"
for r in $(seq 1 16); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for sc in InstancingFoliage Instancing; do
    for k in 0 1 2; do
      b=${BUILDS[$(( (r + k) % 3 ))]}
      ./x64/$b/SherlockEditor.exe $P --scene=$sc.json --exit-after=200 --avg-frames=120 --backend=$be >/dev/null 2>&1
      line=$(grep -a '구간 평균' x64/$b/Logs/SherlockEngine.log | tail -1)
      bdl=$(echo "$line" | grep -o "cpu:BuildDrawList=[0-9.]*" | cut -d= -f2)
      rr=$(echo "$line" | grep -o "cpu:Renderer::Render=[0-9.]*" | cut -d= -f2)
      echo "$r,$be,$sc,$b,$bdl,$rr" >> "$OUT"
    done
  done
done
echo done
