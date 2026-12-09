#!/bin/bash
# 파동 비용 (Release·D3D12, 기본 창 크기): 걸음 1 개 (--rain-wave-step=1) · 4 개 (--frame-dt=1/15 → 누산이 프레임마다 4 걸음) × 3 회.
# 시험용 발 circle, SSR 끔. usage: timing_wave.sh <out file>   (줄: <걸음> r<회> RainWaves 구간·스탯)
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Release/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
for r in 1 2 3; do
  for steps in 1 4; do
    # --rain-time 은 걸음을 프레임마다 1 개로 고정하므로 4 걸음 쪽은 빼고 (젖음은 비 시간이 흐르며 참) --frame-dt 만
    case $steps in 1) f=(--rain-wave-step=1 --rain-time=12);; 4) f=(--frame-dt=0.0666667);; esac
    log=$("$EXE" --project="$PROJ" --scene=PuddleWater.json "--cam-look=0,1.7,-4;0,0.6,8" --backend=d3d12 --exit-after=300 --avg-frames=200 \
      --ssr=0 --rain-wave-test=circle --rain-wave-test-at=-2.7,-6.3 "${f[@]}" 2>&1)
    line=$(echo "$log" | grep "구간 ms" | sed 's/.*구간 ms//' | tr ' ' '\n' | grep -E '^gpu:(Frame|RainWaves)=' | tr '\n' ' ')
    echo "steps$steps r$r $line $(echo "$log" | grep -o 'waveSteps=[0-9]*' | tail -1)" >> "$OUT"
  done
done
