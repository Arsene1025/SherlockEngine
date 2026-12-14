#!/bin/bash
# 사용: shoot.sh <이름> <exe 폴더> <scene> <cam-look> [추가 플래그...]
#   EA=<프레임> 으로 --exit-after 를 바꿈 (기본 30). 결과: $OUT/<이름>.png, $OUT/<이름>.log
#   ImGui 는 현재 폴더의 imgui.ini 를 읽으므로, 씬 뷰 크기(732×445)를 고정하려고 $RUN/imgui.canonical.ini 를 복사한 뒤 $RUN 에서 실행함.
#   imgui.canonical.ini 는 1280×720 창, 씬 뷰 (233,72)-(963,515) 배치를 한 번 저장해 둔 것.
name=$1; bin=$2; scene=$3; cam=$4; shift 4
ROOT=${ROOT:-/c/Users/User/Desktop/SherlockEngine}
OUT=${OUT:-$(pwd)/shots}; RUN=${RUN:-$(pwd)/run}; EA=${EA:-30}; mkdir -p "$OUT"
P="$(cygpath -w $ROOT/Projects/SherlockTestScenes/SherlockTestScenes.sherlock)"
cp $RUN/imgui.canonical.ini $RUN/imgui.ini; cd $RUN && "$bin/SherlockEditor.exe" --project="$P" --scene=$scene "--cam-look=$cam" --exit-after=$EA --screenshot="$(cygpath -w $OUT/$name.png)" "$@" > $OUT/$name.log 2>&1
echo "$name exit=$? errors=$(grep -c '\[오류\]' $OUT/$name.log) warns=$(grep '\[경고\]' $OUT/$name.log | grep -vc 'Live ID3D11Device')"
