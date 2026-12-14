# python -I rain2.py tag...  비 줄기 대비: 씬 뷰 안 벽 (WALL) · 바닥 (FLOOR) 상자에서 프레임마다 가로 기울기 − 픽셀별 최솟값 (150~166, 17 장)
import os, sys, numpy as np
from PIL import Image
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
SV = (233, 72)
WALL = (290, 45, 450, 80); FLOOR = (20, 390, 700, 440)   # 씬 뷰 기준
def grad(p, b):
    x0, y0, x1, y1 = b
    y = np.asarray(Image.open(p).convert("RGB").crop((x0 + SV[0], y0 + SV[1], x1 + SV[0], y1 + SV[1])), dtype=float) @ [0.2126, 0.7152, 0.0722]
    return np.abs(np.diff(y, axis=1))
for t in sys.argv[1:]:
    out = []
    for b in (WALL, FLOOR):
        g = np.stack([grad(os.path.join(D, f"{t}_{f}.png"), b) for f in range(150, 167)])
        out.append((g - g.min(0)).mean())
    print(f"{t:12s} 벽 {out[0]:.3f}  바닥 {out[1]:.3f}")
