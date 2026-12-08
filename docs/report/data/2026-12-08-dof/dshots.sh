#!/bin/bash
# 테스트 맵 DepthOfField.json 의 DOF 시점·설정별 스크린샷. usage: dshots.sh <out dir> [extra flags...]
#   EXE= 로 실행 파일 (기본 x64/Debug), ONLY="a b" 로 일부만. 시점은 모두 --cam-look=0,1.4,0;0,1.4,10 --cam-fov=20.
#   이름: <백엔드>_<설정>_v<디버그 뷰>. 설정 manual = 씬 그대로 (f/1.4 수동 4 m), off = --dof=0,
#   p8 / p2 = 화면 점 방식 (8 m·2 m 기둥 위 점, --dof-speed=0 으로 바로), obj = Celeste 오브젝트, fit = Celeste 에 맞추기.
#   값을 받는 플래그는 모두 = 가 있어야 읽힘 (--dof-fit=1, --dof=0).
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; shift 1
mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
run() { # name flags...
  local name=$1; shift 1
  if [ -n "$ONLY" ] && [[ " $ONLY " != *" $name "* ]]; then return; fi
  "$EXE" --project="$PROJ" --scene=DepthOfField.json "--cam-look=0,1.4,0;0,1.4,10" --cam-fov=20 --exit-after=40 --frame-dt=0.0166667 \
    --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? $(grep -o 'dof=[0-9] dofFocus=[^ ]* dofTarget=[^ ]* dofFStop=[^ ]* dofNear=[^ ]* dofFar=[^ ]*' "$OUT/$name.log")"
}
for b in d3d12 d3d11; do
  run ${b}_manual_v0 --backend=$b "$@"
  run ${b}_manual_v23 --backend=$b --debug-view=23 "$@"
  run ${b}_off_v0 --backend=$b --dof=0 "$@"
done
run d3d12_manual_v0_again --backend=d3d12 "$@"
run d3d12_p8_v0 --backend=d3d12 --dof-focus-mode=point --dof-focus-point=0.65,0.5 --dof-speed=0 "$@"
run d3d12_p8_v23 --backend=d3d12 --dof-focus-mode=point --dof-focus-point=0.65,0.5 --dof-speed=0 --debug-view=23 "$@"
run d3d12_p2_v23 --backend=d3d12 --dof-focus-mode=point --dof-focus-point=0.25,0.5 --dof-speed=0 --debug-view=23 "$@"
run d3d12_obj_v23 --backend=d3d12 --dof-focus-object=Celeste --debug-view=23 "$@"
run d3d12_fit_v0 --backend=d3d12 --dof-focus-object=Celeste --dof-fit=1 "$@"
run d3d12_fit_v23 --backend=d3d12 --dof-focus-object=Celeste --dof-fit=1 --debug-view=23 "$@"
