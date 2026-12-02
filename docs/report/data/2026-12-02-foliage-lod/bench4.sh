#!/bin/bash
# 메시 LOD 측정 (최종 소스). 변형 넷: before = x64/ReleaseBefore (커밋 de3badb), off = x64/Release --mesh-lod=0,
#   hard = --lod-fade=0 (1단계: 15 m 에서 바로 바꿈), fade = 기본 (2단계: 14~16 m 디더 크로스페이드).
# 사용: bench4.sh <구간 CSV> <FPS CSV> <첫 라운드> <끝 라운드>  — 블루스크린 뒤 이어 돌릴 수 있게 라운드 범위를 받고, 한 줄씩 바로 씀.
#   구간: 200 프레임 실행의 마지막 120 프레임 Profiler 평균 (--avg-frames=120).
#   FPS: (800 프레임 종료 시각 − 200 프레임 종료 시각) / 600.
#   홀수 라운드 d3d11, 짝수 라운드 d3d12. 라운드마다 변형 순서를 돌림. 씬 InstancingFoliage, 기본 카메라, 에디터 1280×720, vsync 끔.
cd C:/Users/User/Desktop/SherlockEngine
OUT1="$1"; OUT2="$2"; R0="${3:-1}"; R1="${4:-8}"
P="--project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock --scene=InstancingFoliage.json"
VARS=(before off hard fade)
KEYS="cpu:GUI cpu:Engine::Render cpu:Renderer::Render cpu:BuildDrawList cpu:MainPass cpu:Present gpu:Frame gpu:GBuffer gpu:ShadowPass"
[ -f "$OUT1" ] || echo "round,backend,variant,$(echo $KEYS | tr ' ' ',')" > "$OUT1"
[ -f "$OUT2" ] || echo "round,backend,variant,t200,t800,frame_ms,fps" > "$OUT2"
exe() { case $1 in before) echo "x64/ReleaseBefore";; *) echo "x64/Release";; esac; }
arg() { case $1 in off) echo "--mesh-lod=0";; hard) echo "--lod-fade=0";; *) echo "";; esac; }
endtime() { grep -a "프레임 뒤 종료" $1/Logs/SherlockEngine.log | tail -1 | grep -o "[0-9.]*\]" | head -1 | tr -d ']'; }
for r in $(seq $R0 $R1); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for k in 0 1 2 3; do
    v=${VARS[$(( (r + k) % 4 ))]}; d=$(exe $v); a=$(arg $v)
    ./$d/SherlockEditor.exe $P --exit-after=200 --avg-frames=120 --backend=$be $a >/dev/null 2>&1
    line=$(grep -a '구간 평균' $d/Logs/SherlockEngine.log | tail -1); vals=""
    for key in $KEYS; do vals="$vals,$(echo "$line" | grep -o "$key=[0-9.]*" | head -1 | cut -d= -f2)"; done
    echo "$r,$be,$v$vals" >> "$OUT1"
    t1=$(endtime $d)   # 같은 200 프레임 실행의 종료 시각
    ./$d/SherlockEditor.exe $P --exit-after=800 --backend=$be $a >/dev/null 2>&1
    t2=$(endtime $d)
    python -I -c "t1=$t1;t2=$t2;ms=(t2-t1)*1000/600;print(f'$r,$be,$v,$t1,$t2,{ms:.4f},{1000/ms:.2f}')" >> "$OUT2"
  done
done
echo "bench-done $R0..$R1"
