# 잔상: TAA 끔에서 맨 벽인 곳(벽 중앙값 ±4, 밝은 것 둘레 3 px 팽창해 뺌)에서 변형이 벽보다 6 넘게 밝은 양의 합 / 프레임, 벽 영역 = 바닥 위 행
import os, sys, numpy as np
from PIL import Image
from numpy.lib.stride_tricks import sliding_window_view as sw
S = "shots"; L = np.array([0.2126, 0.7152, 0.0722]); B = (233, 72, 963, 515)
ld = lambda t, f: np.asarray(Image.open(f"{S}/{t}_{f}.png").convert("RGB").crop(B), np.float64) @ L
ref = sys.argv[1]
def dil(m, r=3):
    p = np.pad(m, r); return sw(p, (2 * r + 1, 2 * r + 1)).any((-1, -2))
for t in sys.argv[2:]:
    tot = cnt = 0
    for f in range(60, 92):
        n = ld(ref, f)[:285]; y = ld(t, f)[:285]
        wall = np.median(n, 1, keepdims=True)
        plain = ~dil(np.abs(n - wall) > 4)
        ex = (y - wall - 6).clip(0) * plain
        tot += ex.sum(); cnt += (ex > 0).sum()
    print(f"{t:10s} 잔상 합 {tot / 32:8.0f}  픽셀 {cnt / 32:6.0f}")
