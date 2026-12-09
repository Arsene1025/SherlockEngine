#!/bin/bash
# 안정성 (계획 5장): 속력 상한(waveSpeed 를 크게 줘 PrepareRainWaves 가 자르게), 격자 8 m / 1024 (칸이 가장 작아 k 가 상한에 가장 가까움),
# 반감기 5 초, 시험용 발 circle, 36000 걸음 (--rain-wave-step=1, 10 분 분량). 임시 사본 씬 PuddleWaterStability.json 을 만들었다가 지움.
# 디버그 뷰 25 를 frame 600·6000·18000·36000 에서 찍음. usage: stability.sh <out dir>
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Release/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
SC="$ROOT/Projects/SherlockTestScenes/Assets/Scenes"
python - "$(cygpath -w "$SC")" <<'PY'
import json, os, sys
sc = sys.argv[1]
s = json.load(open(os.path.join(sc, "PuddleWater.json"), encoding="utf-8-sig"))
rains = [c for o in s["objects"] for c in o.get("components", []) if c.get("type") == "Rain"]
assert len(rains) == 1, "Rain 컴포넌트를 못 찾음"
rains[0].update(waveSize=8.0, waveResolution=1024, waveSpeed=100.0, waveHalfLife=5.0)
json.dump(s, open(os.path.join(sc, "PuddleWaterStability.json"), "w", encoding="utf-8"), indent=2)
PY
trap 'rm -f "$SC/PuddleWaterStability.json"' EXIT
for n in 600 6000 18000 36000; do
  "$EXE" --project="$PROJ" --scene=PuddleWaterStability.json --exit-after=$n --rain-time=12 --rain-wave-step=1 --rain-wave-test=circle --rain-wave-test-at=-2.7,-6.3 \
    "--cam-look=-2.7,6,-6.29;-2.7,0,-6.3" --debug-view=25 --backend=d3d12 --screenshot="$(cygpath -w "$OUT/stab_$n.png")" > "$OUT/stab_$n.log" 2>&1
  echo "frame $n rc=$? $(grep -o 'waves=.*' "$OUT/stab_$n.log" | tail -1) $(grep -o '높이장 생성.*' "$OUT/stab_$n.log" | tail -1)"
done
PYTHONIOENCODING=utf-8 python - "$(cygpath -w "$OUT")" <<'PY'
import sys, os
import numpy as np
from PIL import Image
for n in (600, 6000, 18000, 36000):
    im = np.asarray(Image.open(os.path.join(sys.argv[1], "stab_%d.png" % n)).convert("RGB")).astype(int)[71:516, 232:964]
    r, b = im[:, :, 0], im[:, :, 2]
    print("frame %d: R 최대 %d, B 최대 %d, 포화(255) 픽셀 R %d B %d" % (n, r.max(), b.max(), (r == 255).sum(), (b == 255).sum()))
PY
