#!/bin/bash
# 회귀 스크린샷 24 장 (SSR 꺼짐·WaterInteractor 없음 = 이 작업 전과 같은지). usage: shots.sh <exe dir> <out dir> [extra flags...]
EXE="$1/SherlockEditor.exe"; OUT="$(realpath -m "$2")"; shift 2
mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
run() { # name scene flags...
  local name=$1 scene=$2; shift 2
  "$EXE" --project="$PROJ" --scene=$scene --exit-after=40 --frame-dt=0.0166667 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$?"
}
for s in Sponza DeferredMaterials ManyLights64 DamagedHelmet Dissolve Highlight InstancingFoliage TaaEdges MasterChiefWalk SponzaSsao; do run d12_$s $s.json --backend=d3d12 "$@"; done
run d12_Ocean Ocean.json --backend=d3d12 --ocean-time=1 "$@"
run d12_Rain Rain.json --backend=d3d12 --rain-time=3 "$@"
run d11_Rain Rain.json --backend=d3d11 --rain-time=3 "$@"
run fwd_Rain Rain.json --backend=d3d12 --deferred=0 --rain-time=3 "$@"
run d12_InstancingRain InstancingRain.json --backend=d3d12 --rain-time=3 "$@"
run d12_LightningRain LightningRain.json --backend=d3d12 --rain-time=3 "$@"
run d12_DepthOfField DepthOfField.json --backend=d3d12 "$@"
for s in DeferredMaterials DamagedHelmet Sponza; do run fwd_$s $s.json --backend=d3d12 --deferred=0 "$@"; done
for s in DeferredMaterials Sponza; do run d11_$s $s.json --backend=d3d11 "$@"; done
run d12_Preview InstancingPreview.json --backend=d3d12 "--select=Preview Camera" "$@"
run d12_TaaSkin TaaSkin.json --backend=d3d12 "$@"
