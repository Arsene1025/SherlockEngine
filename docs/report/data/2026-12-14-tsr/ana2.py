# python -I ana2.py <a-b> tag...  씬 뷰 전체: 이웃 프레임 |dY| 평균, >4·>16 비율, 마지막 프레임 선명도 (BOX 환경 변수 x0,y0,x1,y1)
import os, sys, numpy as np
from PIL import Image
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
L = np.array([0.2126, 0.7152, 0.0722])
x0, y0, x1, y1 = map(int, os.environ.get("BOX", "233,72,963,515").split(","))
a, b = map(int, sys.argv[1].split("-"))
for t in sys.argv[2:]:
    fr = [np.asarray(Image.open(os.path.join(D, f"{t}_{f}.png")).convert("RGB").crop((x0, y0, x1, y1)), dtype=float) @ L
          for f in range(a, b + 1) if os.path.exists(os.path.join(D, f"{t}_{f}.png"))]
    ds = [np.abs(fr[i + 1] - fr[i]) for i in range(len(fr) - 1)]
    m = np.mean([d.mean() for d in ds]); p4 = np.mean([(d > 4).mean() for d in ds]) * 100; p16 = np.mean([(d > 16).mean() for d in ds]) * 100
    sharp = np.abs(np.diff(fr[-1], axis=1)).mean()
    print(f"{t:16s} |dY| {m:6.3f}  >4 {p4:5.2f}%  >16 {p16:5.2f}%  선명도 {sharp:6.2f}  ({len(fr)} 장)")
