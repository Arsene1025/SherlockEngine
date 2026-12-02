#!/bin/bash
# A: rdtsc 구간 분해. 60 회, 홀수 d3d11 / 짝수 d3d12. 한 줄 = 실행 한 번 (프레임 60~179 평균)
cd C:/Users/User/Desktop/SherlockEngine
L=x64/Release/Logs/SherlockEngine.log
OUT="$1"
echo "run,backend,frames,items,bdl_rdtsc_run,pairNs,pairMs,slot,mainPso,material,matFind,matCheck,shadowPso,occluder,gbuffer,fill,profiler_bdl_avg120" > "$OUT"
for i in $(seq 1 60); do
  if [ $((i % 2)) -eq 1 ]; then b=d3d11; else b=d3d12; fi
  ./x64/Release/SherlockEditor.exe --project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock --scene=InstancingFoliage.json --exit-after=200 --avg-frames=120 --backend=$b >/dev/null 2>&1
  sub=$(grep -a "\[SUB\]" $L | tail -1 | sed 's/.*\[SUB\] //' | sed 's/[a-zA-Z]*=//g' | tr ' ' ',')
  pb=$(grep -a '구간 평균' $L | tail -1 | grep -o "cpu:BuildDrawList=[0-9.]*" | cut -d= -f2)
  echo "$i,$b,$sub,$pb" >> "$OUT"
done
