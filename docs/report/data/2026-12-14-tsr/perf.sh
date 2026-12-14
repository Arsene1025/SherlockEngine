#!/bin/bash
# perf.sh <scene> <tag> args...  : 400 프레임, 마지막 200 프레임 평균 (--avg-frames), gpu:Frame · TaaPass · TsrPass · MainPass
ROOT='C:\Users\User\Desktop\SherlockEngine-tsr'; EXE="$ROOT\\x64\\Release\\SherlockEditor.exe"
scene=$1; tag=$2; shift 2
"$EXE" "--project=$ROOT\\Projects\\SherlockTestScenes\\SherlockTestScenes.sherlock" "--scene=$scene" --exit-after=400 --avg-frames=200 --gizmos=0 --light-icons=selected "$@" > shots/perf_$tag.log 2>&1
line=$(grep "구간 평균 ms" shots/perf_$tag.log)
printf "%-14s" "$tag"; for k in gpu:Frame gpu:MainPass gpu:TaaPass gpu:TsrPass gpu:TsrPrepare gpu:TsrAccumulate; do v=$(echo "$line" | grep -o " $k=[0-9.]*" | cut -d= -f2); printf " %s=%s" "${k#gpu:}" "${v:--}"; done; echo
