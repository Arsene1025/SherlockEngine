# 멈춘 화면, 동그라미 친 띠(행 96~224, 캐릭터 열 520~800 뺌): 이웃 프레임 |dY| 평균·>8 비율, 밝은 선(TAA 끔에서 7x7 평균보다 25 넘게 밝고 Y>100) 위
import sys, numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722]); FR = range(300, 332)
def box(y, k):
    r = k // 2; p = np.pad(y, r, mode="edge"); c = np.pad(p.cumsum(0).cumsum(1), ((1, 0), (1, 0))); h, w = y.shape
    return (c[k:k + h, k:k + w] - c[:h, k:k + w] - c[k:k + h, :w] + c[:h, :w]) / (k * k)
ld = lambda t, f: np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB"), np.float64) @ L
ref = np.mean([ld(sys.argv[1], f) for f in FR], 0)
band = np.zeros_like(ref, bool); band[96:224] = True; band[:, 520:800] = False
line = band & ((ref - box(ref, 7)) > 25) & (ref > 100)
print(f"띠 {band.sum()} px, 밝은 선 {line.sum()} px")
for t in sys.argv[1:]:
    Y = [ld(t, f) for f in FR]; d = [np.abs(Y[i + 1] - Y[i]) for i in range(len(Y) - 1)]
    m = np.mean(Y, 0)
    print(f"{t:10s} 띠 |dY| {np.mean([x[band].mean() for x in d]):.3f} >8 {np.mean([(x[band] > 8).mean() for x in d]) * 100:5.2f}%   선 |dY| {np.mean([x[line].mean() for x in d]):.3f} >8 {np.mean([(x[line] > 8).mean() for x in d]) * 100:5.2f}%   선 밝기 {m[line].mean():6.1f}")
