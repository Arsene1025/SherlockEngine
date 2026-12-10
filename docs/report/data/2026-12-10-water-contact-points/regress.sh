#!/bin/bash
# 회귀: PuddleWater.json 의 기존 캐릭터(MasterChief, points 없음)가 작업 전후로 같은지. usage: regress.sh <out dir> [scene]
# 작업 전 빌드(01c8143)로 한 번, 최종 코드로 한 번 찍고 cmp.py 로 비교. 로그의 waves= 줄(waveFeet·waveStepTotal)도 비교.
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; SCENE="${2:-PuddleWater.json}"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
shot() { # name frames flags...
  local name=$1 n=$2; shift 2
  "$EXE" --project="$PROJ" --scene="$SCENE" --exit-after=$n --frame-dt=0.0166667 --rain-time=12 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? $(grep -cE '\[실패\]|GPU-BASED VALIDATION|CORRUPTION' "$OUT/$name.log") errors  $(grep -o 'waves=.*' "$OUT/$name.log" | tail -1)"
}
shot edit_main 20 "--cam-look=0,1.7,-4;0,0.6,8"
shot play_main 90 "--cam-look=0,1.7,-4;0,0.6,8" --play=1
shot play_top_v25 90 "--cam-look=1.5,6,-1;1.5,0,3" --play=1 --debug-view=25
shot play_chief 90 "--cam-look=1.5,1.4,0.5;1.5,0.2,3" --play=1
