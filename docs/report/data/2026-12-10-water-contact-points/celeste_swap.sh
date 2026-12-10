#!/bin/bash
# Celeste 모델 교체(Nereides-Engine 의 애니메이션 118개 판) 전후 비교: CharacterMaterials.json 편집 모드 두 시점. usage: celeste_swap.sh <out dir>
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
shot() { local name=$1; shift
  "$EXE" --project="$PROJ" --scene=CharacterMaterials.json --exit-after=20 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? $(grep -cE '\[실패\]' "$OUT/$name.log") errors  $(grep -o "Celeste.gltf.*클립 [0-9]*\|애니메이션 [0-9]*" "$OUT/$name.log" | head -1)"; }
shot face
shot whole "--cam-look=0,1.0,-3.2;0,0.9,0"
