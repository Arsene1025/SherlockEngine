# 파동 펄스 측정: 디버그 뷰 25 스크린샷 → 높이 h (m) → 링 반지름·진폭. usage: wave_measure.py <dir>
import sys, numpy as np
from PIL import Image
D = sys.argv[1]
def lin(c):
    c = c / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
def load(name):
    a = np.array(Image.open(f"{D}/{name}.png").convert("RGB")).astype(float)
    return a
# 1 m 주기 보정: 디버그 뷰 11 (frac(월드 위치)) 의 R = frac(x). 화면 가로줄에서 frac 이 0 으로 떨어지는 곳 사이 간격
cal = load("calib")
y0 = 72 + 221
row = lin(cal[y0, 233:963, 0])
drops = [i for i in range(1, len(row)) if abs(row[i - 1] - row[i]) > 0.5]
pxm = np.mean(np.diff(drops))
print("frac(x) 떨어지는 곳:", drops, "→ px/m = %.2f" % pxm)
def height(name):
    a = load(name)[72:515, 233:963]
    return (lin(a[:, :, 0]) - lin(a[:, :, 2])) / 100.0
def radial(h, cx, cy, nb=120):
    H, W = h.shape; yy, xx = np.mgrid[:H, :W]
    r = np.sqrt((yy - cy) ** 2 + (xx - cx) ** 2)
    idx = np.floor(r).astype(int).ravel(); ok = idx < nb
    s = np.bincount(idx[ok], h.ravel()[ok], nb); s2 = np.bincount(idx[ok], (h.ravel()[ok]) ** 2, nb); n = np.bincount(idx[ok], minlength=nb)
    mean = s / np.maximum(n, 1); var = s2 / np.maximum(n, 1) - mean ** 2
    return mean, (var * n).sum()
def profile(h):
    # 중심: 링이 원이면 같은 반지름 안의 분산이 가장 작음. 무게 중심에서 시작해 0.5 px 간격으로 찾음
    H, W = h.shape; w = np.abs(h); yy, xx = np.mgrid[:H, :W]
    cy0, cx0 = (w * yy).sum() / w.sum(), (w * xx).sum() / w.sum()
    best = None
    for step, span in ((2.0, 24), (0.5, 3)):
        cands = [(cx0 + dx, cy0 + dy) for dx in np.arange(-span, span + 1e-6, step) for dy in np.arange(-span, span + 1e-6, step)]
        scored = [(radial(h, cx, cy)[1], cx, cy) for cx, cy in cands]
        _, cx0, cy0 = min(scored)
    mean, _ = radial(h, cx0, cy0)
    return cx0, cy0, np.arange(len(mean)) + 0.5, mean
def peak(x, y, i):
    if 0 < i < len(y) - 1:
        a, b, c = y[i - 1], y[i], y[i + 1]
        d = a - 2 * b + c
        return x[i] + (0.5 * (a - c) / d if d != 0 else 0)
    return x[i]
res = {}
for name in sys.argv[2:]:
    h = height(name)
    cx, cy, x, p = profile(h)
    imin = int(np.argmin(p)); imax = int(np.argmax(p))
    # 바깥 양의 봉우리: 음의 봉우리 바깥에서 가장 큰 값
    iout = imin + int(np.argmax(p[imin:]))
    res[name] = (peak(x, p, imin), p[imin], peak(x, p, iout), p[iout])
    print("%-8s 중심 (%.1f, %.1f)  음의 봉우리 r=%.2f px (%.4f m) h=%.5f m   바깥 양의 봉우리 r=%.2f px (%.4f m) h=%.5f m   max|h|=%.5f" %
          (name, cx, cy, res[name][0], res[name][0] / pxm, p[imin], res[name][2], res[name][2] / pxm, p[iout], np.abs(h).max()))
