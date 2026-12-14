# 걷다 멈춤 (KJW 플레이, autoInput 1.0:Right:2.0). 정지 배경 = 프레임 170~300 동안 TAA 끔 이웃 프레임 차가 늘 2 이하인 픽셀 (캐릭터·HUD 빠짐)
# 구간마다 배경의 이웃 프레임 |dY| 평균과 >8 비율. 밝은 선 = TAA 끔에서 위아래 3 행 중앙값보다 20 넘게 밝고 Y>90
import sys, numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722])
ld = lambda t, f: np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB"), np.float64) @ L
N = {f: ld("w_noaa", f) for f in range(168, 301)}
static = np.ones_like(N[170], bool)
for f in range(170, 301): static &= np.abs(N[f] - N[f - 1]) <= 2
static[:80] = False; static[600:] = False
n = N[300]; p = np.pad(n, ((3, 3), (0, 0)), mode="edge"); med = np.median(np.stack([p[i:i + n.shape[0]] for i in (0, 1, 2, 4, 5, 6)]), 0)
line = static & ((n - med) > 20) & (n > 90)
print(f"정지 배경 {static.sum()} px, 그중 밝은 선 {line.sum()} px")
bins = [(121, 150), (150, 165), (165, 175), (175, 190), (190, 220), (220, 260), (260, 301)]
print("구간       " + "".join(f"{a:>4}~{b - 1:<4}    " for a, b in bins))
for t in sys.argv[1:]:
    d = {}; prev = ld(t, 120)
    for f in range(121, 301):
        c = ld(t, f); d[f] = np.abs(c - prev); prev = c
    row = "  ".join(f"{np.mean([d[f][static].mean() for f in range(a, b)]):5.2f}/{np.mean([d[f][line].mean() for f in range(a, b)]):5.2f}" for a, b in bins)
    print(f"{t:9s} {row}")
print("(각 칸 = 배경 전체 / 밝은 선, 이웃 프레임 |dY|. 카메라는 ~70~160 프레임에 움직임)")
