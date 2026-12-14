#!/bin/bash
# 순서대로 (병렬 금지: 스크립트 DLL 잠금으로 배너가 생겨 씬 뷰가 밀림)
# 환경: SCENE (기본 Tsr.json), FR (기본 150-166), VIEW (기본 Tsr 시점 인자, "none" = 씬 카메라)
SCENE=${SCENE:-Tsr.json}
if [ "$VIEW" = "none" ]; then VA=(--gizmos=0 --light-icons=selected)
elif [ -n "$VIEW" ]; then VA=("$VIEW" --gizmos=0 --light-icons=selected)
else VA=('--cam-look=0,1.6,0;0,1.6,10' --cam-fov=40 --gizmos=0 --light-icons=selected); fi
while read tag args; do
  [ -z "$tag" ] && continue
  python cap.py $tag $SCENE ${FR:-150-166} "${VA[@]}" $args
  grep -q "Scripts of project\|LoadLibrary failed" shots/$tag.log && echo "  !! $tag 스크립트 배너"
done
