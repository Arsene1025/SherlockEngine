#!/bin/bash
# 파동 속력·감쇠·벽 (계획 5장). 시험용 발 pulse (2 mm, 걸음 0 에 한 번) 를 열린 물 (−2.7, −6.3) 에 두고 6 m 위에서 내려다봄, --rain-wave-step=1.
#   calib       디버그 뷰 11 (frac(월드 위치)) — px/m 보정
#   p30 p60 p90 디버그 뷰 25, 걸음 30·60·90 (반감기 씬 값 1 초)
#   p60_hl1 p60_hl5  걸음 60, --rain-wave-halflife=1·5 (감쇠 비)
#   wall80      pulse 를 웅덩이 가장자리 (−0.74, −5.46) 에, 걸음 80 (반사파·벽 칸)
# 측정: python wave_measure.py <out dir> p30 p60 p90 p60_hl1 p60_hl5 (링 반지름·진폭), wave_ref.py (CPU 기준), wave_cmp.py (GPU·CPU 단면 비교).
# usage: waves.sh <out dir>
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
TOP=("--cam-look=-2.7,6,-6.29;-2.7,0,-6.3" --rain-time=12 --rain-wave-step=1 --frame-dt=0.0166667 --backend=d3d12)
shot() { # name steps flags...
  local name=$1 n=$2; shift 2
  "$EXE" --project="$PROJ" --scene=PuddleWater.json --exit-after=$((n + 1)) --screenshot="$(cygpath -w "$OUT/$name.png")" "${TOP[@]}" "$@" > "$OUT/$name.log" 2>&1
  echo "$name $(grep -o 'waveStepTotal=[0-9]*' "$OUT/$name.log" | tail -1)"
}
shot calib 9 --debug-view=11 --rain-wave-test=pulse --rain-wave-test-at=-2.7,-6.3
for n in 30 60 90; do shot p$n $n --debug-view=25 --rain-wave-test=pulse --rain-wave-test-at=-2.7,-6.3; done
for hl in 1 5; do shot p60_hl$hl 60 --debug-view=25 --rain-wave-test=pulse --rain-wave-test-at=-2.7,-6.3 --rain-wave-halflife=$hl; done
shot wall80 80 --debug-view=25 --rain-wave-test=pulse --rain-wave-test-at=-0.74,-5.46
