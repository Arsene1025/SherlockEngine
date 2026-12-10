#!/bin/bash
# Release GPU 시간 (docs/features/vfx-gpu-particles/particle-idle-skip-plan.html 3.3). ParticleIdleSkip.json 기본 시점, 지금 engine.ini 창 크기,
# 실제 시간(고정 스텝 아님), --exit-after=300 --avg-frames=200 구간 평균, 백엔드 × 설정(off = --particle-idle-skip=0, on = 기본) × 3 회.
# 출력 줄: "<backend> <off|on> r<회> 파티클 통계 · gpu:구간=평균 ms …"
# usage: timing.sh <out file> [extra flags...]
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Release/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; shift 1
EXTRA=("$@")
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
for be in d3d11 d3d12; do
  for r in 1 2 3; do
    for mode in off on; do
      case $mode in off) f=(--particle-idle-skip=0);; on) f=();; esac
      log=$("$EXE" --project="$PROJ" --scene=ParticleIdleSkip.json --backend=$be --exit-after=300 --avg-frames=200 "${f[@]}" "${EXTRA[@]}" 2>&1)
      part=$(echo "$log" | grep "파티클 emitters" | sed 's/.*파티클 //')
      avg=$(echo "$log" | grep "구간 평균 ms" | sed 's/.*프레임)//' | tr ' ' '\n' | grep -E '^gpu:(Frame|ParticleSim|ParticleSort|MainPass)=|^frame=' | tr '\n' ' ')
      echo "$be $mode r$r $part · $avg" >> "$OUT"
    done
  done
done
