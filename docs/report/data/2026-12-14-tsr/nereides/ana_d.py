# DockToCarrier 재생 300~316, 1280x720 (최대화). HUD·안내 글·캐릭터를 뺀 화면 전체와 먼 복도(500~800, 140~270)
import os, sys, numpy as np
from PIL import Image
S = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots"); L = np.array([0.2126, 0.7152, 0.0722])
H, W = 720, 1280
ex = np.zeros((H, W), bool); ex[0:30, 0:420] = True; ex[155:205, 15:350] = True; ex[95:145, 480:800] = True; ex[270:620, 560:720] = True
far = np.zeros((H, W), bool); far[140:270, 500:800] = True; far &= ~ex
rest = ~ex
def load(t): return [np.asarray(Image.open(os.path.join(S, f"{t}_{f}.png")).convert("RGB"), np.float64) @ L for f in range(300, 317)]
def st(ys, m):
    ds = [np.abs(ys[i + 1] - ys[i])[m] for i in range(len(ys) - 1)]
    return np.mean([d.mean() for d in ds]), np.mean([(d > 4).mean() for d in ds]) * 100, np.mean([(d > 16).mean() for d in ds]) * 100
def sharp(ys, m):
    y = np.mean(ys, 0); g = np.abs(np.diff(y, axis=1))[:, :-0 or None]
    return np.abs(np.diff(y, axis=1))[m[:, 1:]].mean()
print(f"{'':9s} {'전체 |dY| >4 >16':>22s}   {'먼 복도 |dY| >4 >16':>24s}   선명도(전체)")
for t in sys.argv[1:]:
    ys = load(t); a = st(ys, rest); b = st(ys, far)
    print(f"{t:9s} {a[0]:6.3f} {a[1]:5.2f}% {a[2]:5.2f}%   {b[0]:6.3f} {b[1]:5.2f}% {b[2]:5.2f}%   {sharp(ys, rest):6.2f}")
