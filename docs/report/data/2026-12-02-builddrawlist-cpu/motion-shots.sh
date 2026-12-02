#!/bin/bash
cd C:/Users/User/Desktop/SherlockEngine
S="${SHOTS:-shots}"; mkdir -p "$S"; CMP=docs/report/data/2026-12-02-builddrawlist-cpu/cmp.py
while read -r tag args; do
  [ -z "$tag" ] && continue
  for be in d3d11 d3d12; do
    for t in b1 b2 s2; do
      case $t in b*) B=ReleaseBefore;; s*) B=ReleaseStage2;; esac
      ./x64/$B/SherlockEditor.exe --project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock --frame-dt=0.0166667 --exit-after=90 --backend=$be --screenshot=$S/m_${tag}_${be}_$t.png $args >/dev/null 2>&1
    done
    echo "$tag $be b1-b2[$(python -I $CMP $S/m_${tag}_${be}_b1.png $S/m_${tag}_${be}_b2.png | sed 's/.*: //')] b1-s2[$(python -I $CMP $S/m_${tag}_${be}_b1.png $S/m_${tag}_${be}_s2.png | sed 's/.*: //')] b2-s2[$(python -I $CMP $S/m_${tag}_${be}_b2.png $S/m_${tag}_${be}_s2.png | sed 's/.*: //')]"
  done
done <<'LIST'
instVel --scene=Instancing.json --debug-view=17
instTaa --scene=Instancing.json --taa=1 --motion-blur=1
mblur --scene=MotionBlur.json --motion-blur=1
taamb --scene=TaaMotionBlur.json
taaedge --scene=TaaEdges.json
mcPlayVel --scene=MasterChiefWalk.json --play=1 --debug-view=17
mcPlayTaa --scene=MasterChiefWalk.json --play=1 --taa=1 --motion-blur=1
LIST
