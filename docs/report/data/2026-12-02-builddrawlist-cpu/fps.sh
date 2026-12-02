#!/bin/bash
# FPS: 씬 둘 × 세 빌드, 6 라운드(홀수 d3d11·짝수 d3d12). 프레임 간격 = (800 프레임 종료 시각 − 200 프레임 종료 시각) / 600
cd C:/Users/User/Desktop/SherlockEngine
OUT="$1"; P="--project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock"
BUILDS=(ReleaseBefore ReleaseStage1 ReleaseStage2)
echo "round,backend,scene,build,t200,t800,frame_ms,fps" > "$OUT"
for r in $(seq 1 6); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for sc in InstancingFoliage Instancing; do
    for k in 0 1 2; do
      b=${BUILDS[$(( (r + k) % 3 ))]}
      ./x64/$b/SherlockEditor.exe $P --scene=$sc.json --exit-after=200 --backend=$be >/dev/null 2>&1
      t1=$(grep -a "프레임 뒤 종료" x64/$b/Logs/SherlockEngine.log | tail -1 | grep -o "[0-9.]*\]" | head -1 | tr -d ']')
      ./x64/$b/SherlockEditor.exe $P --scene=$sc.json --exit-after=800 --backend=$be >/dev/null 2>&1
      t2=$(grep -a "프레임 뒤 종료" x64/$b/Logs/SherlockEngine.log | tail -1 | grep -o "[0-9.]*\]" | head -1 | tr -d ']')
      python -I -c "t1=$t1;t2=$t2;ms=(t2-t1)*1000/600;print(f'$r,$be,$sc,$b,$t1,$t2,{ms:.4f},{1000/ms:.2f}')" >> "$OUT"
    done
  done
done
echo fps-done
