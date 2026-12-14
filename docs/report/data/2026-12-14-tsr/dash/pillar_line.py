# 동그라미 친 벽 위 흰 줄(SF_PILLAR_01_Mat 발광) 하나만 따라가며 밝기와 이웃 프레임 변화를 잰다.
# 줄 위치(행)는 TAA 끈 캡처에서 프레임마다 찾고, 같은 행 ±2 의 최댓값을 줄 밝기로 본다.
# 쓰는 법: python -I pillar_line.py  (shots/<tag>_<frame>.png, 프레임 52~117)
import numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722]); FR = range(52, 118)
ld = lambda t, f: np.asarray(Image.open(f'shots/{t}_{f}.png').convert('RGB'), float) @ L
def rows(ref):
    out = {}
    for f in FR:
        y = ld(ref, f); c = [((y[r, 64:520] > 100).sum() + (y[r, 800:1216] > 100).sum()) for r in range(170, 215)]
        out[f] = 170 + int(np.argmax(c))
    return out
cols = np.r_[64:520, 800:1216]
for ref, tags in (('p_noaa', ['p_noaa', 'p_old', 'p_B', 'p_nolwa']), ('p_P15_noaa', ['p_P15_noaa', 'p_P15']), ('p_P10_noaa', ['p_P10_noaa', 'p_P10'])):
    R = rows(ref)
    for t in tags:
        img = np.stack([ld(t, f)[R[f] - 2:R[f] + 3].max(0)[cols] for f in FR])
        d = np.abs(np.diff(img, axis=0)); m = img.mean()
        print(f'{t:12s} 선 밝기 {m:6.1f}  이웃 프레임 |d| {d.mean():5.2f}  |d|/밝기 {d.mean()/m:.3f}  >16 {(d>16).mean()*100:5.1f}%')
