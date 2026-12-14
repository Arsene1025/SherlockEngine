# out/<tag>_A_B.npz 의 블록 행(프레임, 이동 px, |dE|, 평균 E)을 이동 속도 구간별로: 밝은 선 깜빡임 = Σ|dE|/ΣE
import sys, numpy as np
edges = [0, 1.5, 4, 8, 16, 40]
print("이동 px/프레임  " + "".join(f"{a:>4}~{b:<4}    " for a, b in zip(edges, edges[1:])))
for t in sys.argv[1:]:
    r = np.load(f"out/{t}_80_200.npz")["rows"]
    cells = []
    for a, b in zip(edges, edges[1:]):
        m = (r[:, 1] >= a) & (r[:, 1] < b)
        cells.append(f"{r[m, 2].sum() / max(r[m, 3].sum(), 1e-9):.4f}({m.sum():5d})")
    print(f"{t:10s} " + "  ".join(cells))
