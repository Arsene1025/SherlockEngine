# python ana.py <dir> <a-b> tag1 tag2 ... : 이웃 프레임 밝기 차 (씬 뷰)
import sys, os, numpy as np
from PIL import Image
d, fr = sys.argv[1], sys.argv[2]; a, b = map(int, fr.split("-"))
BOX = tuple(map(int, os.environ.get("BOX", "270,95,663,342").split(",")))
def Y(p): return np.asarray(Image.open(p).convert("RGB").crop(BOX), dtype=np.float64) @ np.array([0.2126, 0.7152, 0.0722])
for tag in sys.argv[3:]:
    ys = [Y(os.path.join(d, f"{tag}_{f}.png")) for f in range(a, b + 1) if os.path.exists(os.path.join(d, f"{tag}_{f}.png"))]
    ds = [np.abs(ys[i + 1] - ys[i]) for i in range(len(ys) - 1)]
    print(f"{tag:28s} n={len(ys)} mean|dY| {np.mean([x.mean() for x in ds]):6.3f}  >4 {np.mean([(x>4).mean() for x in ds])*100:5.2f}%  >16 {np.mean([(x>16).mean() for x in ds])*100:5.2f}%")
