# 행 191 근처 흰 선: 프레임마다 TAA 끔에서 선 행(밝은 픽셀이 가장 많은 행)을 찾고, 그 ±3 행의 열마다 최대 밝기를 시간-가로 그림으로
import sys, numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722]); FR = range(52, 118)
ld = lambda t, f: np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB"), np.float64) @ L
rows = {}
for f in FR:
    y = ld("p_noaa", f); c = [((y[r, 64:520] > 120).sum() + (y[r, 800:1216] > 120).sum()) for r in range(150, 240)]
    rows[f] = 150 + int(np.argmax(c))
tags = sys.argv[1:]
panels = []
for t in tags:
    img = np.stack([ld(t, f)[rows[f] - 3:rows[f] + 4].max(0) for f in FR])
    # 열마다 이웃 프레임 차 (선 위만): 왼쪽 64~520, 오른쪽 800~1216
    cols = np.r_[64:520, 800:1216]
    d = np.abs(np.diff(img[:, cols], axis=0)); print(f"{t:10s} 선 최대 밝기 평균 {img[:, cols].mean():6.1f}  이웃 프레임 |d| {d.mean():5.2f}  >16 {(d > 16).mean() * 100:5.1f}%")
    panels.append(np.repeat(img, 6, axis=0))
out = np.concatenate([np.pad(p, ((0, 6), (0, 0)), constant_values=255) for p in panels])
Image.fromarray(np.clip(out, 0, 255).astype(np.uint8)).save("ltrace.png")
print("행", [rows[f] for f in list(FR)[::8]])
