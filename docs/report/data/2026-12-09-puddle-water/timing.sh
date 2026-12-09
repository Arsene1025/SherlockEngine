#!/bin/bash
# Release·D3D12 GPU 시간 (계획 5장 비용). 창 크기 둘 (engine.ini width·height 를 바꿨다가 되돌림) × 설정 × 3 회, --exit-after=300 --avg-frames=200 구간 평균.
#   small = 1280×720 창 (씬 뷰 732×445), hd = 2470×1360 창 (씬 뷰 1922×1085)
#   off = --ssr=0 (파동은 그대로 돎: 테스트 맵의 WaterInteractor 가 있으면 발이 멈춰 있어도 풂), ssr = 씬 그대로 (SSR 켬, 48 걸음),
#   ssr96 = --ssr-steps=96, wave = --ssr=0 + 시험용 발 circle (파동 1 걸음/프레임)
# 시점: small 은 main, hd 는 main·low(낮게 스치는 시점)·top(내려다봄) 셋 (테스트 맵 생성기의 시점). usage: timing.sh <out file> [extra flags...]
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
for size in "small 1280 720" "hd 2470 1360"; do
  set -- $size; name=$1; setsize $2 $3
  if [ $name = small ]; then views="main"; else views="main low top"; fi
  for view in $views; do
  case $view in main) look="0,1.7,-4;0,0.6,8";; low) look="0,0.6,-4;0,0.4,8";; top) look="1.5,6,-1;1.5,0,3";; esac
  for r in 1 2 3; do
    for mode in off ssr ssr96 wave; do
      case $mode in off) f=(--ssr=0);; ssr) f=();; ssr96) f=(--ssr-steps=96);; wave) f=(--ssr=0 --rain-wave-test=circle --rain-wave-test-at=-2.7,-6.3);; esac
      line=$("$EXE" --project="$PROJ" --scene=PuddleWater.json "--cam-look=$look" --rain-time=12 --backend=d3d12 --exit-after=300 --avg-frames=200 \
        "${f[@]}" "${EXTRA[@]}" 2>&1 | grep "구간 ms" | sed 's/.*구간 ms//' | tr ' ' '\n' | grep '^gpu:' | tr '\n' ' ')
      echo "$name $view $mode r$r $line" >> "$OUT"
    done
  done
  done
done
