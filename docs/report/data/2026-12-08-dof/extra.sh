#!/bin/bash
# TAA 연속 두 프레임 · 카메라 미리보기 뷰 · D3D12 GPU 기반 검증. usage: extra.sh <out dir>
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
LOOK=("--cam-look=0,1.4,0;0,1.4,10" --cam-fov=20)
shot() { # name scene frames flags...
  local name=$1 scene=$2 n=$3; shift 3
  "$EXE" --project="$PROJ" --scene=$scene --exit-after=$n --frame-dt=0.0166667 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? $(grep -cE '\[오류\]|GPU-BASED VALIDATION|CORRUPTION' "$OUT/$name.log") errors"
}
# TAA (씬에서 켬): 40·41 프레임, DOF 켬·끔
for n in 40 41; do
  shot taa_on_$n DepthOfField.json $n --backend=d3d12 "${LOOK[@]}"
  shot taa_off_$n DepthOfField.json $n --backend=d3d12 --dof=0 "${LOOK[@]}"
done
# 카메라 미리보기 (DOF 는 기본값 f/2.8 · 수동 4 m 로 켬). v23 은 미리보기에도 CoC 색
shot preview_on InstancingPreview.json 40 --backend=d3d12 "--select=Preview Camera" --dof=1
shot preview_on_v23 InstancingPreview.json 40 --backend=d3d12 "--select=Preview Camera" --dof=1 --debug-view=23
shot preview_off InstancingPreview.json 40 --backend=d3d12 "--select=Preview Camera"
# GBV (D3D12 GPU 기반 검증): 보통·디버그 뷰 23·맞추기
shot gbv_manual DepthOfField.json 20 --backend=d3d12 --gpu-validation=1 "${LOOK[@]}"
shot gbv_v23 DepthOfField.json 20 --backend=d3d12 --gpu-validation=1 --debug-view=23 "${LOOK[@]}"
shot gbv_fit DepthOfField.json 20 --backend=d3d12 --gpu-validation=1 --dof-focus-object=Celeste --dof-fit=1 "${LOOK[@]}"
