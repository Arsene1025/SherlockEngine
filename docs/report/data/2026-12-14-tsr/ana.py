# python ana.py <a-b> <ref_tag> tag...   Tsr.json 정지 화면 지표 (씬 뷰 좌표 = 1280×720 에디터 창)
#  영역: H = 가로 발광 띠, V = 세로 띠 + 살, P = 가는 기둥, R = 나머지 씬 뷰
#  선 밝기 = ref(TAA 끔) 에서 벽보다 12 단계 넘게 밝은 픽셀(가로 띠 영역)의 평균 Y (프레임 평균 화면에서)
#  |dY| = 이웃 프레임 밝기 차 평균, >16 = 16 단계 넘게 바뀐 픽셀 비율, N+8 = 8 프레임 떨어진 프레임끼리
#  선명도 = 마지막 프레임 씬 뷰의 이웃 픽셀 가로 차 평균
import os, sys, numpy as np
from PIL import Image
D = os.environ.get("OUT", os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots"))
L = np.array([0.2126, 0.7152, 0.0722])
a, b = map(int, sys.argv[1].split("-")); FR = range(a, b + 1)
SV = (233, 72, 963, 515)
RECTS = {"H": (360, 225, 555, 335), "V": (700, 235, 810, 325), "P": (395, 165, 485, 440)}
def load(tag):
    return {f: np.asarray(Image.open(os.path.join(D, f"{tag}_{f}.png")).convert("RGB"), dtype=np.float64) @ L
            for f in FR if os.path.exists(os.path.join(D, f"{tag}_{f}.png"))}
def m(rect):
    x0, y0, x1, y1 = rect; k = np.zeros((720, 1280), bool); k[y0:y1, x0:x1] = True; return k
sv = m(SV); rects = {k: m(r) for k, r in RECTS.items()}
rest = sv.copy()
for k in rects.values(): rest &= ~k
ref = load(sys.argv[2]); refm = np.mean(list(ref.values()), 0)
x0, y0, x1, y1 = RECTS["H"]; wall = np.median(refm[y0:y1, x0:x1])
emis = rects["H"] & (refm > wall + 12)
def st(d, mask, lag=1):
    ds = [np.abs(d[f + lag] - d[f])[mask] for f in d if f + lag in d]
    return np.mean([x.mean() for x in ds]), np.mean([(x > 16).mean() for x in ds]) * 100
print(f"선 픽셀 {emis.sum()}  벽 {wall:.1f}")
print(f"{'':12s} {'선밝기':>6s} | {'H |dY|':>7s} {'>16':>6s} | {'V |dY|':>7s} {'>16':>6s} | {'P |dY|':>7s} {'>16':>6s} | {'R |dY|':>7s} {'>16':>6s} {'N+8':>6s} | 선명도")
for t in sys.argv[3:]:
    d = load(t)
    if len(d) < 2: print(t, "없음"); continue
    mean = np.mean(list(d.values()), 0)
    last = d[max(d)]; x0, y0, x1, y1 = SV
    sharp = np.abs(np.diff(last[y0:y1, x0:x1], axis=1)).mean()
    h, v, p, r = st(d, rects["H"]), st(d, rects["V"]), st(d, rects["P"]), st(d, rest); r8 = st(d, rest, 8)
    print(f"{t:12s} {mean[emis].mean():6.1f} | {h[0]:7.3f} {h[1]:5.2f}% | {v[0]:7.3f} {v[1]:5.2f}% | {p[0]:7.3f} {p[1]:5.2f}% | {r[0]:7.3f} {r[1]:5.2f}% {r8[0]:6.3f} | {sharp:6.2f}")
