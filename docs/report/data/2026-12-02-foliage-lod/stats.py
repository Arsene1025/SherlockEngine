# 측정 CSV 요약: 변형별 평균과, 같은 라운드 짝 차이의 평균 ± 표준오차.
# 사용: python stats.py <CSV> [<FPS CSV>]   — 기준 변형은 CSV 에 before 가 있으면 before, 없으면 off (S-steady.csv).
import csv
import math
import sys
from collections import defaultdict

BASE = "before"
VARIANTS = ["before", "off", "hard", "fade"]


def load(path):
    with open(path, encoding="utf-8") as f:
        return list(csv.DictReader(f))


def summarize(rows, columns):
    by = defaultdict(dict)   # (round, backend) -> variant -> row
    for r in rows:
        by[(r["round"], r["backend"])][r["variant"]] = r
    for backend in ("all", "d3d11", "d3d12"):
        keys = [k for k in by if backend == "all" or k[1] == backend]
        if not keys:
            continue
        print(f"== {backend} (라운드 {len(keys)})")
        print("  " + "column".ljust(24) + "".join(v.rjust(9) for v in VARIANTS) + f"   hard-{BASE}".ljust(22) + f"fade-{BASE}".ljust(19) + "fade-hard")
        for c in columns:
            means = []
            for v in VARIANTS:
                vals = [float(by[k][v][c]) for k in keys if v in by[k]]
                means.append(sum(vals) / len(vals) if vals else float("nan"))
            pairs = []
            for a, b in (("hard", BASE), ("fade", BASE), ("fade", "hard")):
                d = [float(by[k][a][c]) - float(by[k][b][c]) for k in keys if a in by[k] and b in by[k]]
                if len(d) >= 2:
                    m = sum(d) / len(d)
                    se = math.sqrt(sum((x - m) ** 2 for x in d) / (len(d) - 1) / len(d))
                    pairs.append(f"{m:+.3f} ± {se:.3f}".ljust(19))
                else:
                    pairs.append("-".ljust(19))
            print("  " + c.ljust(24) + "".join(f"{m:9.3f}" for m in means) + "   " + "".join(pairs))


sections = load(sys.argv[1])
if not any(r["variant"] == "before" for r in sections):
    BASE = "off"
    VARIANTS = ["off", "hard", "fade"]
summarize(sections, [c for c in sections[0] if c not in ("round", "backend", "variant")])
if len(sys.argv) > 2:
    fps = load(sys.argv[2])
    summarize(fps, ["frame_ms", "fps"])
