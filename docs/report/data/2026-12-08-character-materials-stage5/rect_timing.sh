#!/bin/bash
EXE=/c/Users/User/Desktop/SherlockEngine/x64/Release/SherlockEditor.exe
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
OUT=/c/Users/User/AppData/Local/Temp/claude/s/340837005493/scratchpad/s5/rect_timings.txt
: > $OUT
for r in 1 2 3; do for be in d3d11 d3d12; do for v in "Face|0.22,1.63,-0.5;0,1.6,0" "Overview|2.8,3,-8.5;2.8,1,1" "Eyes|3.4,2.4,0.3;4.65,2,1.6"; do for rect in 1 0; do
  name=${v%%|*}; look=${v#*|}
  line=$("$EXE" --project="$PROJ" --scene=CharacterMaterials.json "--cam-look=$look" --backend=$be --sss-rect=$rect --exit-after=300 --avg-frames=200 2>&1 | grep "구간 ms" | grep -o "gpu:Sss=[0-9.]*\|gpu:Frame=[0-9.]*" | tr '\n' ' ')
  echo "$be $name rect=$rect r$r $line" >> $OUT
done; done; done; done
