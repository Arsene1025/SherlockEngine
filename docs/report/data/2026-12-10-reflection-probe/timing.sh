#!/bin/bash
# Release·D3D12 GPU 시간 (docs/features/puddle-water/reflection-probe-plan.html 5장 비용). PuddleWater.json main 시점, 지금 engine.ini 창 크기,
# --exit-after=300 --avg-frames=200 구간 평균, 설정 × 3 회.
#   off       = --reflection-probes=0 (프로브 조회·캡처 없음)
#   probe     = 씬 그대로 (1 프레임째에 한 번 찍고, 그 뒤 평균 구간은 조회 비용만)
#   recapture = --reflection-probe-recapture=1 (매 프레임 다시 찍음 → ProbeCapture 구간이 캡처 한 번의 GPU 시간)
# usage: timing.sh <out file> [extra flags...]
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Release/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; shift 1
EXTRA=("$@")
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
for r in 1 2 3; do
  for mode in off probe recapture; do
    case $mode in off) f=(--reflection-probes=0);; probe) f=();; recapture) f=(--reflection-probe-recapture=1);; esac
    line=$("$EXE" --project="$PROJ" --scene=PuddleWater.json "--cam-look=0,1.7,-4;0,0.6,8" --rain-time=12 --backend=d3d12 --exit-after=300 --avg-frames=200 \
      "${f[@]}" "${EXTRA[@]}" 2>&1 | grep "구간 ms" | sed 's/.*구간 ms//' | tr ' ' '\n' | grep '^gpu:' | tr '\n' ' ')
    echo "$mode r$r $line" >> "$OUT"
  done
done
