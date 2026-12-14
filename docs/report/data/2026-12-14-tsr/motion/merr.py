# python -I merr.py <TAA 끔 태그> tag...  같은 카메라 경로의 TAA 끔과의 차 (60~91 평균): 씬 뷰 |dY| · >16 비율 · 선명도(가로 이웃 차 평균)
import os, sys, numpy as np
from PIL import Image
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
L = np.array([0.2126, 0.7152, 0.0722]); B = (233, 72, 963, 515)
ld = lambda t, f: np.asarray(Image.open(os.path.join(D, f"{t}_{f}.png")).convert("RGB").crop(B), dtype=float) @ L
ref = sys.argv[1]; FR = range(60, 92)
for t in sys.argv[1:]:
    e = [np.abs(ld(t, f) - ld(ref, f)) for f in FR]
    sh = np.mean([np.abs(np.diff(ld(t, f), axis=1)).mean() for f in FR[::4]])
    print(f"{t:12s} TAA 끔과 |dY| {np.mean([x.mean() for x in e]):6.3f}  >16 {np.mean([(x > 16).mean() for x in e]) * 100:5.2f}%  선명도 {sh:5.2f}")
