#!/bin/bash
# usage: shots.sh <exe dir> <out dir> [extra flags...]
EXE="$1/SherlockEditor.exe"; OUT="$(realpath -m "$2")"; shift 2
mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
run() { # name scene flags...
  local name=$1 scene=$2; shift 2
  "$EXE" --project="$PROJ" --scene=$scene --exit-after=40 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$?"
}
for s in Sponza DeferredMaterials ManyLights64 DamagedHelmet Dissolve Highlight InstancingFoliage TaaEdges MasterChiefWalk SponzaSsao; do run d12_$s $s.json "$@"; done
run d12_Ocean Ocean.json --ocean-time=1 "$@"
run d12_Rain Rain.json --rain-time=3 "$@"
for s in DeferredMaterials DamagedHelmet Sponza; do run fwd_$s $s.json --deferred=0 "$@"; done
for s in DeferredMaterials Sponza; do run d11_$s $s.json --backend=d3d11 "$@"; done
run d12_Preview InstancingPreview.json "--select=Preview Camera" "$@"
run d12_TaaSkin TaaSkin.json "$@"
