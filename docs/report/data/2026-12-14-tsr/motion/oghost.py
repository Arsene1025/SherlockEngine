# 움직이는 물체 잔상: TAA 끔에서 물체가 아닌 곳(TAA 끔 − 같은 프레임 이동 없는 TAA 끔 차가 0, 둘레 2 px 팽창 뺌)에서 변형 − TAA 끔 이 +6 넘는 양의 합 / 프레임
# 물체 자리 = TAA 끔 프레임끼리 바뀐 픽셀 (움직이는 것만 바뀜). 꼬리 = 물체 자리 밖 + 지난 32 프레임에 물체가 지나간 띠 안
import sys, numpy as np
from PIL import Image
from numpy.lib.stride_tricks import sliding_window_view as sw
L = np.array([0.2126, 0.7152, 0.0722]); B = (233, 72, 963, 515); FR = range(60, 92)
ld = lambda t, f: np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB").crop(B), np.float64) @ L
def dil(m, r=2): p = np.pad(m, r); return sw(p, (2 * r + 1, 2 * r + 1)).any((-1, -2))
ref = sys.argv[1]; N = np.stack([ld(ref, f) for f in FR])
moved = (np.abs(np.diff(N, axis=0)) > 3).any(0)        # 물체가 지나간 자리 전체
for t in sys.argv[2:]:
    Y = np.stack([ld(t, f) for f in FR]); tot = []; err = []
    for i in range(32):
        obj = dil(np.abs(N[i] - N[max(i - 1, 0)]) > 3) | dil(np.abs(N[i] - np.median(N, 0)) > 6)
        ex = ((Y[i] - N[i] - 6).clip(0)) * (moved & ~obj)
        tot.append(ex.sum())
        err.append(np.abs(Y[i] - N[i])[moved].mean())
    print(f"{t:14s} 꼬리 합 {np.mean(tot[8:]):8.0f}   지나간 자리 TAA끔과 |dY| {np.mean(err[8:]):.3f}")
