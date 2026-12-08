#!/bin/bash
# usage: timing.sh <label> [flags...]  -> appends to timings.txt (Release, 3 runs: Sponza, Face)
L=$1; shift
EXE=${EXE:-/c/Users/User/Desktop/SherlockEngine/x64/Release/SherlockEditor.exe}
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
OUT=/c/Users/User/AppData/Local/Temp/claude/s/340837005493/scratchpad/s5/timings.txt
for r in 1 2 3; do
  for sc in Sponza Face; do
    if [ $sc = Face ]; then a=(--scene=CharacterMaterials.json "--cam-look=0.22,1.63,-0.5;0,1.6,0"); else a=(--scene=Sponza.json); fi
    line=$("$EXE" --project="$PROJ" "${a[@]}" --exit-after=300 --avg-frames=200 "$@" 2>&1 | grep "구간 ms" | sed 's/.*구간 ms//')
    echo "$L $sc r$r $line" >> $OUT
  done
done
