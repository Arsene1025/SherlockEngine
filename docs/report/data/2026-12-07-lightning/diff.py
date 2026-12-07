# 사용: diff.py a.png b.png  — 씬 뷰 (233,72)-(963,515), 전체 화면 x 270~300 은 실행마다 달라지는 띠라 가림. 다른 픽셀 수·최대 차이
import sys
from PIL import Image, ImageChops
a = Image.open(sys.argv[1]).convert('RGB').crop((233, 72, 963, 515))
b = Image.open(sys.argv[2]).convert('RGB').crop((233, 72, 963, 515))
d = ImageChops.difference(a, b)
px = d.load()
w, h = d.size
count = 0; mx = 0
for y in range(h):
    for x in range(w):
        if 270 - 233 <= x <= 300 - 233: continue
        m = max(px[x, y])
        if m > 0:
            count += 1; mx = max(mx, m)
print(f"{count} px (max {mx})")
