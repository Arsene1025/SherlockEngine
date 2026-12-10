# python analyze.py <shots폴더>
import sys, os
import numpy as np
from PIL import Image
d = sys.argv[1]
VIEW = (270, 95, 663, 342)   # 씬 뷰 (툴바 아래)
FAR = (270, 100, 663, 235)   # 먼 벽·창·지평선 쪽

def Y(name, box):
    p = os.path.join(d, name + ".png")
    if not os.path.exists(p): return None
    a = np.asarray(Image.open(p).convert("RGB").crop(box), dtype=np.float64)
    return a @ np.array([0.2126, 0.7152, 0.0722])

def sharp(y):
    return float(np.mean(np.abs(np.diff(y, axis=0))) + np.mean(np.abs(np.diff(y, axis=1))))

print("== 정지: 이웃 프레임 밝기 차 (150~158, 8쌍 평균) ==")
print(f"{'설정':18s} {'먼곳 평균|dY|':>13s} {'먼곳 >4':>9s} {'뷰 평균|dY|':>12s} {'뷰 >4':>8s} {'먼곳 선명도':>10s}")
for ssr in (0, 1):
    for cfg in ("off", "fixed", "adaptive"):
        res = []
        for box in (FAR, VIEW):
            ys = [Y(f"still_{cfg}_ssr{ssr}_{f}", box) for f in range(150, 159)]
            if any(y is None for y in ys): res = None; break
            diffs = [np.abs(ys[i + 1] - ys[i]) for i in range(8)]
            res.append((np.mean([x.mean() for x in diffs]), np.mean([(x > 4).mean() for x in diffs]) * 100))
            if box == FAR: s = sharp(ys[-1])
        if res is None: print(f"{cfg}_ssr{ssr}: 없음"); continue
        print(f"{cfg + '_ssr' + str(ssr):18s} {res[0][0]:13.3f} {res[0][1]:8.2f}% {res[1][0]:12.3f} {res[1][1]:7.2f}% {s:10.2f}")

a, b = Y("still_fixed_ssr0_150", VIEW), Y("still_fixed_ssr0_150_rep", VIEW)
if a is not None and b is not None:
    print(f"\n같은 바이너리 반복 (fixed ssr0 150): 다른 픽셀 {(np.abs(a-b) > 0).sum()}, 최대 {np.abs(a-b).max():.1f}")

print("\n== 이동: 60 프레임째, TAA 끔 화면과의 차 / 선명도 ==")
for label in ("slow", "fast"):
    off = Y(f"motion_{label}_off", VIEW)
    for cfg in ("off", "fixed", "adaptive"):
        y = Y(f"motion_{label}_{cfg}", VIEW)
        if y is None or off is None: continue
        print(f"{label:5s} {cfg:9s} 끔과의 평균|dY| {np.abs(y - off).mean():6.3f}  선명도 {sharp(y):6.2f}")
