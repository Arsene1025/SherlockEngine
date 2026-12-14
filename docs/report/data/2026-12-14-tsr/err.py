# python -I err.py <ref> tag...  기준 (TAA 끔, 같은 카메라 경로) 과의 차: 프레임마다 씬 뷰 |dY| 평균 · >16 비율 (150~166 평균), 마지막 프레임 선명도
import os, sys, numpy as np
from PIL import Image
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
L = np.array([0.2126, 0.7152, 0.0722]); B = (233, 72, 963, 515)
ld = lambda t, f: np.asarray(Image.open(os.path.join(D, f"{t}_{f}.png")).convert("RGB").crop(B), dtype=float) @ L
ref = sys.argv[1]
for t in sys.argv[1:]:
    e = [np.abs(ld(t, f) - ld(ref, f)) for f in range(150, 167)]
    print(f"{t:12s} 기준과 |dY| {np.mean([x.mean() for x in e]):6.3f}  >16 {np.mean([(x > 16).mean() for x in e]) * 100:5.2f}%  선명도 {np.abs(np.diff(ld(t, 166), axis=1)).mean():5.2f}")
