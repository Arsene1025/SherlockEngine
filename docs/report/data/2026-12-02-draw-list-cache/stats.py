# bench.sh 의 CSV 를 씬별로 요약: 변형마다 평균, 같은 라운드 짝 차이의 평균 ± 표준오차.
# 사용: python stats.py bench.csv
import csv
import math
import statistics as st
import sys

rows = list(csv.DictReader(open(sys.argv[1], encoding="utf-8")))
rounds = sorted({r["round"] for r in rows}, key=int)
table = {(r["round"], r["scene"], r["variant"]): r for r in rows}
keys = ["frame", "gpu:Frame", "cpu:Engine::Render", "cpu:BuildDrawList", "cpu:Present", "cpu:GUI", "cpu:Update"]
for scene in sorted({r["scene"] for r in rows}):
    print("##", scene)
    for key in keys:
        mean = {v: st.mean(float(table[(n, scene, v)][key]) for n in rounds) for v in ("head", "off", "on")}

        def paired(a, b):
            xs = [float(table[(n, scene, a)][key]) - float(table[(n, scene, b)][key]) for n in rounds]
            return st.mean(xs), st.stdev(xs) / math.sqrt(len(xs))

        diffs = " ".join(f"{a}-{b}={paired(a, b)[0]:+.3f}±{paired(a, b)[1]:.3f}" for a, b in (("off", "head"), ("on", "head"), ("on", "off")))
        print(f"  {key}: head={mean['head']:.3f} off={mean['off']:.3f} on={mean['on']:.3f} | {diffs}")
    for v in ("head", "off", "on"):
        fps = [1000.0 / float(table[(n, scene, v)]["frame"]) for n in rounds]
        avg = 1000.0 / st.mean(float(table[(n, scene, v)]["frame"]) for n in rounds)
        print(f"  fps {v}: {avg:.0f} ({min(fps):.0f}~{max(fps):.0f})")
