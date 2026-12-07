# 사용: boltsum.py off.png on.png — 씬 뷰에서 (on − off) 의 밝기 합·최댓값·바뀐 픽셀 수 (번개 띠가 남긴 양, 톤매핑 뒤 8 비트)
import sys
from PIL import Image
import numpy as np
a = np.asarray(Image.open(sys.argv[1]).convert('RGB').crop((233, 72, 963, 515)), dtype=np.float64)
b = np.asarray(Image.open(sys.argv[2]).convert('RGB').crop((233, 72, 963, 515)), dtype=np.float64)
d = (b - a).mean(axis=2)
d[:, 270 - 233:301 - 233] = 0
pos = d[d > 2]
print(f"sum={d.clip(min=0).sum():.0f} max={d.max():.0f} px>2={pos.size} brightPx(on>=250)={(b.mean(axis=2) >= 250).sum()}")
