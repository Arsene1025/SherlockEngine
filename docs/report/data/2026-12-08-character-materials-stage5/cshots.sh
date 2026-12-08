#!/bin/bash
# usage: cshots.sh <out dir> [extra flags...]  — 캐릭터 재질 맵 CharacterMaterials.json 의 시점 열하나 (생성기 VIEWS 와 같은 값)
EXE=${EXE:-/c/Users/User/Desktop/SherlockEngine/x64/Debug/SherlockEditor.exe}; OUT="$(realpath -m "$1")"; shift
mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
VIEWS=(
  "Face|0.22,1.63,-0.5;0,1.6,0"
  "FaceDefault|-2.28,1.63,-0.5;-2.5,1.6,0"
  "HairBack|-0.35,1.7,0.6;0,1.55,0"
  "SkinSpheres|5.4,1.2,-1.9;5.4,0.85,0"
  "Eyes|3.4,2.4,0.3;4.65,2,1.6"
  "HairCards|7.25,2,0.2;7.25,2,1.5"
  "Overview|2.8,3,-8.5;2.8,1,1"
  "Plates|-5.5,1,-1.1;-5.5,1,0"
  "Pom|-9,0.75,-2.6;-9,0,-0.9"
  "Marschner|7.95,2,0.2;7.95,2,1.5"
  "HairScatter|6.4,2,0.2;6.4,2,1.5"
)
for v in "${VIEWS[@]}"; do
  n=${v%%|*}; c=${v#*|}
  [ -n "$ONLY" ] && [[ " $ONLY " != *" $n "* ]] && continue
  "$EXE" --project="$PROJ" --scene=CharacterMaterials.json --cam-look="$c" --exit-after=40 --screenshot="$(cygpath -w "$OUT/$n.png")" "$@" > "$OUT/$n.log" 2>&1; echo "$n rc=$?"
done
