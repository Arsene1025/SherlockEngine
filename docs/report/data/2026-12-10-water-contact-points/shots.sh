#!/bin/bash
# 기록 그림과 백엔드 검증. usage: shots.sh <out dir>
#   front_N   재생 N 프레임, Celeste 앞 (파동·SSR 켬)            top_N  같은 프레임, 위에서 디버그 뷰 25 (발 원)
#   d3d12 / gbv  D3D12 재생 90 프레임 / D3D12 GPU 기반 검증 재생 60 프레임 (로그의 오류 줄 수)
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
FRONT="--cam-look=4.5,1.3,1.0;4.5,0.4,5"; TOP="--cam-look=4.5,3.2,4.2;4.5,0,5"
shot() { local name=$1 n=$2; shift 2
  "$EXE" --project="$PROJ" --scene=PuddleWater.json --exit-after=$n --frame-dt=0.0166667 --rain-time=12 --play=1 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? $(grep -cE '\[실패\]|GPU-BASED VALIDATION|CORRUPTION|D3D12 ERROR' "$OUT/$name.log") errors  $(grep -o 'waves=.*' "$OUT/$name.log" | tail -1)"; }
for n in 60 84 112; do shot front_$n $n "$FRONT"; shot top_$n $n "$TOP" --debug-view=25; done
shot d3d11 90 "$FRONT" --backend=d3d11
shot d3d12 90 "$FRONT" --backend=d3d12
shot gbv 60 "$FRONT" --backend=d3d12 --gpu-validation=1
