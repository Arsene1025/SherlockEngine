# 씬 뷰 영역 비교: python cmp.py <a폴더> <b폴더>. 1280×720 에디터 창의 씬 뷰 (270,72)-(663,342).
import sys, os
from PIL import Image, ImageChops
a, b = sys.argv[1], sys.argv[2]
box = (270, 72, 663, 342)
for f in sorted(os.listdir(b)):
    if not f.endswith('.png'): continue
    pa = os.path.join(a, f)
    if not os.path.exists(pa): print(f, 'no base'); continue
    A = Image.open(pa).convert('RGB').crop(box); B = Image.open(os.path.join(b, f)).convert('RGB').crop(box)
    d = ImageChops.difference(A, B)
    px = sum(1 for p in d.getdata() if max(p) > 0)
    mx = max(max(p) for p in d.getdata())
    print(f"{f:36s} diff px={px:6d} max={mx}")
