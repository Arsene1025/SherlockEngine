# 사용: python cmp.py a.png b.png  — 씬 뷰 (233,72)-(963,515) 만, 전체 화면 x 270~300 띠는 가림. 다른 픽셀 수와 최대 차이
import sys
import numpy as np
from PIL import Image
a = np.asarray(Image.open(sys.argv[1]).convert('RGB')).astype(int)
b = np.asarray(Image.open(sys.argv[2]).convert('RGB')).astype(int)
d = np.abs(a - b).max(-1)
d[:, 270:300] = 0
d = d[72:515, 233:963]
print(f"{sys.argv[1].split('/')[-1]} vs {sys.argv[2].split('/')[-1]}: diff px {int((d > 0).sum())}, max {int(d.max())}")
