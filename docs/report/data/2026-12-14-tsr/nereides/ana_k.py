import os, sys, numpy as np
from PIL import Image, ImageFilter
D = os.path.dirname(os.path.abspath(__file__)); S = os.path.join(D, "shots")
L = np.array([0.2126, 0.7152, 0.0722]); FR = list(range(300, 317))
def load(tag, fr=FR):
    out = {}
    for f in fr:
        p = os.path.join(S, f"{tag}_{f}.png")
        if os.path.exists(p): out[f] = np.asarray(Image.open(p).convert("RGB"), dtype=np.float64) @ L
    return out
H, W = 720, 1280
excl = np.zeros((H, W), bool); excl[0:95, 0:270] = True; excl[620:670, 480:800] = True; excl[200:720, 500:790] = True
on_no = load("k_on_noaa", range(300, 317)); off_no = load("k_off_noaa", range(300, 317))
def clean(d):
    med = np.median(np.stack(list(d.values())), 0)
    return {f: y for f, y in d.items() if np.abs(y - med)[~excl].mean() < 2.0}
on_no = clean(on_no); off_no = clean(off_no)
diff = np.mean(list(on_no.values()), 0) - np.mean(list(off_no.values()), 0)
emis = (diff > 12) & ~excl
near = (np.asarray(Image.fromarray((emis * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(5))) > 0) & ~excl
rest = ~excl & ~near
def stat(d, mask, lag=1):
    ds = [np.abs(d[f + lag] - d[f])[mask] for f in d if f + lag in d]
    return np.mean([x.mean() for x in ds]), np.mean([(x > 4).mean() for x in ds]) * 100, np.mean([(x > 16).mean() for x in ds]) * 100, len(ds)
print(f"발광 {emis.sum()} px, 둘레 포함 {near.sum()}, 나머지 {rest.sum()}")
print(f"{'':6s} {'나머지 |dY| >4 >16':>24s} {'발광+둘레 |dY| >4 >16':>26s}  {'N vs N+8 나머지':>16s}  선 밝기  쌍수")
for t in sys.argv[1:]:
    d = load(t); n0 = len(d); d = clean(d)
    r = stat(d, rest); e = stat(d, near); p8 = stat(d, rest, 8)
    lineY = np.mean(list(d.values()), 0)[emis].mean()
    print(f"{t:9s} {r[0]:7.3f} {r[1]:5.2f}% {r[2]:5.2f}%   {e[0]:7.3f} {e[1]:5.2f}% {e[2]:5.2f}%   {p8[0]:7.3f}        {lineY:6.1f}  {r[3]} (뺀 프레임 {n0 - len(d)})")
