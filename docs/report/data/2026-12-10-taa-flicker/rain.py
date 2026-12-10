# python rain.py <dir> tag... : 4회 (tag_r1..r4 _150) 의 가로 기울기 - 픽셀별 최솟값 기준선
import sys, os, numpy as np
from PIL import Image
d = sys.argv[1]
SKY = (275, 100, 560, 160); FLOOR = (275, 250, 660, 330)
def grad(p, box):
    y = np.asarray(Image.open(p).convert("RGB").crop(box), dtype=float) @ [0.2126, 0.7152, 0.0722]
    return np.abs(np.diff(y, axis=1))
for tag in sys.argv[2:]:
    out = []
    for box in (SKY, FLOOR):
        g = np.stack([grad(os.path.join(d, f"{tag}r{i}_150.png"), box) for i in range(1, 5)])
        out.append((g - g.min(0)).mean())
    print(f"{tag:10s} sky {out[0]:.3f}  floor {out[1]:.3f}")
