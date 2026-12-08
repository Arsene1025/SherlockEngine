#!/bin/bash
# 초점 이동 (지수 감쇠) 확인. 화면 점 방식 (0.25, 0.5), 빠르기 8. 1~2 프레임은 기본 화각, 3 프레임째 --cam-look·--cam-fov=20 으로
# 점 아래 물체가 바뀌어 목표가 2 m 기둥 앞면으로 건너뜀. --exit-after=N 마다 로그의 dofFocus (GPU 리드백, 몇 프레임 전 값) 를 적음.
# usage: converge.sh <out dir>   → <out dir>/converge.txt
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
: > "$OUT/converge.txt"
for n in 2 3 4 5 6 7 8 9 10 12 15 20 30 40 60; do
  "$EXE" --project="$PROJ" --scene=DepthOfField.json "--cam-look=0,1.4,0;0,1.4,10" --cam-fov=20 --exit-after=$n --frame-dt=0.0166667 \
    --backend=d3d12 --dof-focus-mode=point --dof-focus-point=0.25,0.5 "$@" > "$OUT/c$n.log" 2>&1
  echo "frame=$n $(grep -o 'dofFocus=[^ ]*' "$OUT/c$n.log")" | tee -a "$OUT/converge.txt"
done
