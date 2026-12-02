#!/bin/bash
# 세 빌드(Before·Stage1·Stage2) 비교. M1: 구간 평균(마지막 120 프레임), 3 씬 × 3 빌드 × 60 라운드.
# 라운드마다 빌드 순서를 돌리고, 홀수 라운드 d3d11 / 짝수 d3d12. M2: FPS (200·800 프레임 종료 시각 차 / 600).
cd C:/Users/User/Desktop/SherlockEngine
OUT1="$1"; OUT2="$2"
P="--project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock"
BUILDS=(ReleaseBefore ReleaseStage1 ReleaseStage2)
KEYS="cpu:Update cpu:GUI cpu:Engine::Render cpu:Renderer::Render cpu:BuildDrawList cpu:ShadowPass cpu:MainPass cpu:Present gpu:Frame"
echo "round,backend,scene,build,$(echo $KEYS | tr ' ' ',')" > "$OUT1"
for r in $(seq 1 60); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for sc in InstancingFoliage Instancing MasterChiefWalk; do
    for k in 0 1 2; do
      b=${BUILDS[$(( (r + k) % 3 ))]}
      ./x64/$b/SherlockEditor.exe $P --scene=$sc.json --exit-after=200 --avg-frames=120 --backend=$be >/dev/null 2>&1
      line=$(grep -a '구간 평균' x64/$b/Logs/SherlockEngine.log | tail -1)
      vals=""
      for key in $KEYS; do v=$(echo "$line" | grep -o "$key=[0-9.]*" | head -1 | cut -d= -f2); vals="$vals,$v"; done
      echo "$r,$be,$sc,$b$vals" >> "$OUT1"
    done
  done
done
echo "round,backend,build,t200,t800,frame_ms,fps" > "$OUT2"
for r in $(seq 1 10); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for k in 0 1 2; do
    b=${BUILDS[$(( (r + k) % 3 ))]}
    ./x64/$b/SherlockEditor.exe $P --scene=InstancingFoliage.json --exit-after=200 --backend=$be >/dev/null 2>&1
    t1=$(grep -a "프레임 뒤 종료" x64/$b/Logs/SherlockEngine.log | tail -1 | grep -o "[0-9.]*\]" | head -1 | tr -d ']')
    ./x64/$b/SherlockEditor.exe $P --scene=InstancingFoliage.json --exit-after=800 --backend=$be >/dev/null 2>&1
    t2=$(grep -a "프레임 뒤 종료" x64/$b/Logs/SherlockEngine.log | tail -1 | grep -o "[0-9.]*\]" | head -1 | tr -d ']')
    python -I -c "t1=$t1;t2=$t2;ms=(t2-t1)*1000/600;print(f'$r,$be,$b,$t1,$t2,{ms:.4f},{1000/ms:.2f}')" >> "$OUT2"
  done
done
echo done
