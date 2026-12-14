# KJW 옆걸음 깜빡임 (열 블록). 선 행 = TAA 끔에서 위아래 3 행 중앙값보다 20 넘게 밝고 Y>90 인 픽셀이 40 개 넘는 행 (프레임 절반 넘게)
# 선 행마다 16 px 열 블록의 초과분 합 E(t, r, b). 깜빡임 = |ΔE_변형 − ΔE_TAA끔| 평균 / TAA 끔 E 평균 (블록 안으로 선이 들고 나는 몫은 TAA 끔과 같아 빠짐)
import sys, numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722]); B = (233, 72, 963, 515); FR = range(60, 92)
ld = lambda t, f: np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB").crop(B), np.float64) @ L
def excess(Y):
    p = np.pad(Y, ((3, 3), (0, 0)), mode="edge")
    return Y - np.median(np.stack([p[i:i + Y.shape[0]] for i in (0, 1, 2, 4, 5, 6)]), 0)
ref = sys.argv[1]
N = np.stack([ld(ref, f) for f in FR]); EN = np.stack([excess(x) for x in N])
lines = np.where((((EN[:, :, 20:708] > 20) & (N[:, :, 20:708] > 90)).sum(2) > 40).mean(0) > 0.5)[0]
lines = lines[lines < 360]   # 아래쪽 가까운 난간 물체 뺌
def blocks(E): return E[:, lines, 20:708].clip(0, None).reshape(32, len(lines), 43, 16).sum(3)
BN = blocks(EN); n = BN.mean(); dN = np.diff(BN, axis=0)
print(f"선 행 {len(lines)} 개")
for t in sys.argv[2:]:
    Y = np.stack([ld(t, f) for f in FR]); E = np.stack([excess(x) for x in Y]); Bv = blocks(E)
    fl = np.abs(np.diff(Bv, axis=0) - dN).mean() / n
    sh = np.mean([np.abs(np.diff(Y[i], axis=1)).mean() for i in range(0, 32, 4)])
    print(f"{t:12s} 선 보존 {Bv.mean() / n:.3f}  깜빡임 {fl:.3f}  선명도 {sh:.2f}")
