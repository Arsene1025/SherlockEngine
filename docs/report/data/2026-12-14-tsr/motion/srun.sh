#!/bin/bash
# Sponza 씬 카메라 + 옆걸음 --cam-move (입력: <tag> [인자...]), 150~166 프레임
export ROOT=${ROOT:-'C:\Users\User\Desktop\SherlockEngine'}
R=$(cygpath -u "$ROOT")/x64/Release
cp "$R/imgui.ini" imgui_backup.ini 2>/dev/null; cp imgui_fixed.ini "$R/imgui.ini"
while read tag args; do
  [ -z "$tag" ] && continue
  python cap.py $tag Sponza.json 150-166 --gizmos=0 --light-icons=selected --cam-move=0,0,0.02 $args
done
cp imgui_backup.ini "$R/imgui.ini"
