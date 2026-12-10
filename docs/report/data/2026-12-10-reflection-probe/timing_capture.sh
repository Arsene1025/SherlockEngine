#!/bin/bash
# 캡처 한 번의 GPU 시간 내역 (Release·D3D12, --reflection-probe-recapture=1, 5 회). ProbeCapture = 면 6 장 그리기 + ProbeCopy × 6 + ProbePrefilter.
# usage: timing_capture.sh <out file> [extra flags...]
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Release/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; shift 1
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
for r in 1 2 3 4 5; do
  line=$("$EXE" --project="$PROJ" --scene=PuddleWater.json "--cam-look=0,1.7,-4;0,0.6,8" --rain-time=12 --backend=d3d12 --exit-after=300 --avg-frames=200 \
    --reflection-probe-recapture=1 "$@" 2>&1 | grep "구간 ms" | sed 's/.*구간 ms//' | tr ' ' '\n' | grep -E '^gpu:(Frame|MainPass|Probe)' | tr '\n' ' ')
  echo "r$r $line" >> "$OUT"
done
