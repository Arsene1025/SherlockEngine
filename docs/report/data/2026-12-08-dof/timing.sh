#!/bin/bash
# Release·D3D12 GPU 시간. 창 크기 셋 (engine.ini width·height 를 바꿨다가 되돌림) × 설정 셋 × 3 회, --exit-after=300 --avg-frames=200 구간 평균.
#   small = 1280×720 창 (씬 뷰 732×445), hd = 2470×1360 창 (씬 뷰 1922×1085), big = 6400×3600 창 (씬 뷰 4576×1146, 높이는 여기서 멈춤)
#   off = --dof=0, focus = 씬 그대로 (f/1.4, 4 m — Celeste·4 m 기둥 둘레가 선명), blur = --dof-focus=0.7 (거의 전부 반경 상한)
# usage: timing.sh <out file> [extra flags...]   (줄: <크기> <설정> r<회> gpu:… 만)
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Release/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; shift 1
INI=$ROOT/SherlockEngine/Assets/Config/engine.ini
EXTRA=("$@")
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
BAK=$(mktemp); cp "$INI" "$BAK"; trap 'cp "$BAK" "$INI"; rm -f "$BAK"' EXIT
setsize() { python -c "
import re,sys
p=sys.argv[1]; s=open(p,'rb').read().decode('utf-8')
s=re.sub(r'(?m)^width = \d+','width = '+sys.argv[2],s); s=re.sub(r'(?m)^height = \d+','height = '+sys.argv[3],s)
open(p,'wb').write(s.encode('utf-8'))" "$(cygpath -w "$INI")" $1 $2; }
for size in "small 1280 720" "hd 2470 1360" "big 6400 3600"; do
  set -- $size; name=$1; setsize $2 $3
  for r in 1 2 3; do
    for mode in off focus blur; do
      case $mode in off) f=(--dof=0);; focus) f=();; blur) f=(--dof-focus=0.7);; esac
      line=$("$EXE" --project="$PROJ" --scene=DepthOfField.json "--cam-look=0,1.4,0;0,1.4,10" --cam-fov=20 --backend=d3d12 --exit-after=300 --avg-frames=200 \
        "${f[@]}" "${EXTRA[@]}" 2>&1 | grep "구간 ms" | sed 's/.*구간 ms//' | tr ' ' '\n' | grep '^gpu:' | tr '\n' ' ')
      echo "$name $mode r$r $line" >> "$OUT"
    done
  done
done
