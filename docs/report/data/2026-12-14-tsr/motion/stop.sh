#!/bin/bash
# 움직이다 멈춤. 입력: <tag> <px/프레임> <멈출 프레임> [인자...]. x 이동, 멈춘 자리에 띠 가운데. 찍는 프레임 FR (기본 60-140)
export ROOT=${ROOT:-'C:\Users\User\Desktop\SherlockEngine'}
R=$(cygpath -u "$ROOT")/x64/Release
cp "$R/imgui.ini" imgui_backup.ini 2>/dev/null; cp imgui_fixed.ini "$R/imgui.ini"
while read tag px stop args; do
  [ -z "$tag" ] && continue
  read cmd <<< $(python -c "
v=$px*0.023; x0=-3.2-v*($stop-2)
print(f'--cam-look={x0:.4f},1.6,0;{x0:.4f},1.6,10 --cam-move={v:.5f},0,0,$stop')")
  python cap.py $tag Tsr.json ${FR:-60-140} --cam-fov=40 --gizmos=0 --light-icons=selected $cmd $args
done
cp imgui_backup.ini "$R/imgui.ini"
