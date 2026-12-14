import os, sys, numpy as np
from PIL import Image
S = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
FR = range(300, 309)
L = np.array([0.2126, 0.7152, 0.0722])
def load(tag): return [np.asarray(Image.open(os.path.join(S, f"{tag}_{f}.png")).convert("RGB"), dtype=np.float64) for f in FR if os.path.exists(os.path.join(S, f"{tag}_{f}.png"))]
tags = [t for t in ["on_taa", "on_byp", "off_taa", "off_byp", "on_noaa", "off_noaa"] if os.path.exists(os.path.join(S, f"{t}_300.png"))]
imgs = {t: load(t) for t in tags}
Y = {t: [i @ L for i in v] for t, v in imgs.items()}
for t in Y:   # 번개 번쩍임 등 평균 밝기가 튀는 프레임 제외
    med = np.median([y.mean() for y in Y[t]])
    keep = [y for y in Y[t] if abs(y.mean() - med) < 1.0]
    if len(keep) != len(Y[t]): print(f"{t}: {len(Y[t]) - len(keep)} 프레임 제외")
    Y[t] = keep
H, W = Y["on_taa"][0].shape
excl = np.zeros((H, W), bool)
excl[0:95, 0:270] = True          # HUD
excl[620:670, 480:800] = True     # 안내 글
excl[200:720, 500:790] = True     # 캐릭터 (대기 애니메이션)
# 발광 픽셀: TAA 끔에서 켬 평균 - 끔 평균 이 12 단계 넘게 밝은 곳
diff = np.mean(Y["on_noaa"], 0) - np.mean(Y["off_noaa"], 0)
emis = (diff > 12) & ~excl
# 발광 가장자리 주변 2 px 띠 (선 자체 + 둘레)
from PIL import ImageFilter
m = Image.fromarray((emis * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))
emisNear = (np.asarray(m) > 0) & ~excl
rest = ~excl & ~emisNear
print(f"발광 픽셀 {emis.sum()}  (둘레 포함 {emisNear.sum()}), 나머지 {rest.sum()}")
def stat(ys, mask):
    ds = [np.abs(ys[i+1]-ys[i])[mask] for i in range(len(ys)-1)]
    return np.mean([d.mean() for d in ds]), np.mean([(d>4).mean() for d in ds])*100, np.mean([(d>16).mean() for d in ds])*100
print(f"{'':10s} {'전체(제외 후)':>24s} {'발광+둘레':>24s} {'나머지':>24s}")
for t in tags:
    r = [stat(Y[t], ~excl), stat(Y[t], emisNear), stat(Y[t], rest)]
    y0 = np.mean(Y[t], 0); sharp = (np.abs(np.diff(y0, axis=1))[:, :-0 or None][~excl[:, 1:]].mean())
    lineY = np.mean(Y[t], 0)[emis].mean()
    print(f"{t:10s} " + "  ".join(f"{a:6.3f} {b:5.2f}% {c:5.2f}%" for a, b, c in r), f" n={len(Y[t])} 선명도 {sharp:5.2f} 발광픽셀평균밝기 {lineY:6.1f}")
# 히트맵: 이웃 프레임 차 평균 ×25
for t in [t for t in ["on_taa", "off_taa", "on_byp"] if t in Y]:
    ys = Y[t]; hm = np.mean([np.abs(ys[i+1]-ys[i]) for i in range(len(ys)-1)], 0)
    hm[excl] = 0
    Image.fromarray(np.clip(hm*25, 0, 255).astype(np.uint8)).save(os.path.join(os.path.dirname(S), f"heat_{t}.png"))
Image.fromarray((emis*255).astype(np.uint8)).save(os.path.join(os.path.dirname(S), "emis_mask.png"))
