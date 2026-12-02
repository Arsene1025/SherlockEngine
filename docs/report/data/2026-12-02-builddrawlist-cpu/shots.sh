#!/bin/bash
# 사용: shots.sh <빌드폴더 이름> <접미사> <씬 목록...>  — 두 백엔드로 스크린샷
cd C:/Users/User/Desktop/SherlockEngine
B=$1; T=$2; shift 2
S="${SHOTS:-shots}"; mkdir -p "$S"
for sc in "$@"; do for be in d3d11 d3d12; do
  ./x64/$B/SherlockEditor.exe --project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock --scene=$sc.json --exit-after=60 --frame-dt=0.0166667 --backend=$be --screenshot=$S/${sc}_${be}_$T.png $EXTRA >/dev/null 2>&1
  n=$(grep -a -c "\[실패\]\|\[오류\]" x64/$B/Logs/SherlockEngine.log)
  [ "$n" != "0" ] && echo "$sc $be $T errors=$n"
done; done
