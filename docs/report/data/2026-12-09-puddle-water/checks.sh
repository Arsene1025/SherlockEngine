#!/bin/bash
# 계획 5장 검증 묶음: 백엔드 일치 · GBV · 대상 밖 픽셀 그대로 · 포워드는 SSR 없음 · 재현성. usage: checks.sh <out dir>
# 결과 PNG 와 로그는 <out dir>, 비교 숫자는 checks_cmp.py 가 출력.
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
MAIN=("--cam-look=0,1.7,-4;0,0.6,8" --rain-time=12)
WAVE=(--rain-wave-step=1 --rain-wave-test=circle --rain-wave-test-at=-2.7,-6.3)
shot() { # name frames flags...
  local name=$1 n=$2; shift 2
  "$EXE" --project="$PROJ" --scene=PuddleWater.json --exit-after=$n --frame-dt=0.0166667 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? $(grep -cE '\[오류\]|GPU-BASED VALIDATION|CORRUPTION' "$OUT/$name.log") errors  $(grep -o 'waves=.*' "$OUT/$name.log" | tail -1)"
}
# 백엔드: SSR·파동 켬 (시험용 발이 웅덩이 위를 돎, 시점은 그 발이 보이는 곳), D3D11 vs D3D12
for b in d3d11 d3d12; do
  shot be_$b 60 --backend=$b "--cam-look=-2.7,1.7,-9.5;-2.7,0,-6.3" --rain-time=12 "${WAVE[@]}"
  shot be_main_$b 60 --backend=$b "${MAIN[@]}"
done
# 재현성: 같은 플래그 두 번 (frame 120)
shot rep_a 120 --backend=d3d12 "--cam-look=-2.7,1.7,-9.5;-2.7,0,-6.3" --rain-time=12 "${WAVE[@]}"
shot rep_b 120 --backend=d3d12 "--cam-look=-2.7,1.7,-9.5;-2.7,0,-6.3" --rain-time=12 "${WAVE[@]}"
# 대상 밖 픽셀: SSR 켬/끔 + 디버그 뷰 24 (G = 대상, R = 신뢰도)
shot ssr_on 20 --backend=d3d12 "${MAIN[@]}" --rain-waves=0
shot ssr_off 20 --backend=d3d12 "${MAIN[@]}" --rain-waves=0 --ssr=0
shot ssr_v24 20 --backend=d3d12 "${MAIN[@]}" --rain-waves=0 --debug-view=24
# 포워드: SSR 설정과 상관없이 같은 그림
shot fwd_on 20 --backend=d3d12 "${MAIN[@]}" --deferred=0
shot fwd_off 20 --backend=d3d12 "${MAIN[@]}" --deferred=0 --ssr=0
# GBV (D3D12 GPU 기반 검증): SSR·파동·캐릭터 재생, 디버그 뷰 24·25
shot gbv_play 60 --backend=d3d12 --gpu-validation=1 "${MAIN[@]}" --play=1
shot gbv_wave 60 --backend=d3d12 --gpu-validation=1 "--cam-look=-2.7,1.7,-9.5;-2.7,0,-6.3" --rain-time=12 "${WAVE[@]}"
shot gbv_v24 30 --backend=d3d12 --gpu-validation=1 "${MAIN[@]}" --debug-view=24
shot gbv_v25 30 --backend=d3d12 --gpu-validation=1 "${MAIN[@]}" --debug-view=25 --play=1
