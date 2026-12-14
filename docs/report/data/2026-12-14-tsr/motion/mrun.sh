#!/bin/bash
# 순서대로 이동 캡처. 입력 줄: <tag> <축 x|y> <px/프레임> [추가 인자...]
# Tsr 맵, 벽 z=14 에서 1 px = 0.023 m. 60~91 프레임 (32 장) 을 찍음. 찍는 구간 가운데(76 프레임)에 띠 가운데가 오게 시작점을 잡음
export ROOT=${ROOT:-'C:\Users\User\Desktop\SherlockEngine'}
R=$(cygpath -u "$ROOT")/x64/Release
cp "$R/imgui.ini" imgui_backup.ini 2>/dev/null; cp imgui_fixed.ini "$R/imgui.ini"
while read tag ax px args; do
  [ -z "$tag" ] && continue
  read cmd <<< $(python -c "
v=$px*0.023
if '$ax'=='x':
    x0=-3.2-v*76; print(f'--cam-look={x0:.4f},1.6,0;{x0:.4f},1.6,10 --cam-move={v:.5f},0,0')
else:
    y0=1.9-v*76; print(f'--cam-look=-3.2,{y0:.4f},0;-3.2,{y0:.4f},10 --cam-move=0,{v:.5f},0')
")
  python cap.py $tag Tsr.json 60-91 --cam-fov=40 --gizmos=0 --light-icons=selected $cmd $args
done
cp imgui_backup.ini "$R/imgui.ini"
