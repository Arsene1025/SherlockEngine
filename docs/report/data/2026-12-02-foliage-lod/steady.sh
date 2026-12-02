#!/bin/bash
# 메시 LOD 정상 상태 측정 (최종 소스). 변형 셋: off = --mesh-lod=0, hard = --lod-fade=0 (1단계), fade = 기본 (2단계).
# 사용: steady.sh <CSV> <첫 라운드> <끝 라운드>  — 한 줄씩 바로 씀.
#   실행 하나 = 1500 프레임, 마지막 1200 프레임의 Profiler 평균(--avg-frames=1200)과 같은 창의 실제 시계 프레임 간격(frame, EditorAutomation).
#   홀수 라운드 d3d11, 짝수 라운드 d3d12. 라운드마다 변형 순서를 돌림. 씬 InstancingFoliage, 기본 카메라, 에디터 1280×720, vsync 끔.
#   x64/ReleaseBefore 는 frame 을 쓰지 않는 옛 빌드라 넣지 않음 (off 와 Before 비교는 bench4.sh 의 B4-*.csv).
cd C:/Users/User/Desktop/SherlockEngine
OUT="$1"; R0="${2:-1}"; R1="${3:-6}"
P="--project=Projects/SherlockTestScenes/SherlockTestScenes.sherlock --scene=InstancingFoliage.json"
VARS=(off hard fade)
KEYS="frame cpu:GUI cpu:Engine::Render cpu:Renderer::Render cpu:BuildDrawList cpu:MainPass cpu:Present gpu:Frame gpu:GBuffer gpu:ShadowPass"
[ -f "$OUT" ] || echo "round,backend,variant,$(echo $KEYS | tr ' ' ',')" > "$OUT"
arg() { case $1 in off) echo "--mesh-lod=0";; hard) echo "--lod-fade=0";; *) echo "";; esac; }
for r in $(seq $R0 $R1); do
  if [ $((r % 2)) -eq 1 ]; then be=d3d11; else be=d3d12; fi
  for k in 0 1 2; do
    v=${VARS[$(( (r + k) % 3 ))]}
    ./x64/Release/SherlockEditor.exe $P --exit-after=1500 --avg-frames=1200 --backend=$be $(arg $v) >/dev/null 2>&1
    line=$(grep -a '구간 평균' x64/Release/Logs/SherlockEngine.log | tail -1); vals=""
    for key in $KEYS; do vals="$vals,$(echo "$line" | grep -o " $key=[0-9.]*" | head -1 | cut -d= -f2)"; done
    echo "$r,$be,$v$vals" >> "$OUT"
  done
done
echo "steady-done $R0..$R1"
