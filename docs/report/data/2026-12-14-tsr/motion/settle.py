# 멈춘 뒤 가라앉음: 띠 영역(행 158~258, 열 = TAA 끔 마지막 프레임에서 띠가 있는 열)의 프레임 간 |dY| 평균, 구간별
import sys, numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722]); B = (233, 72, 963, 515)
ld = lambda t, f: np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB").crop(B), np.float64) @ L
ref = sys.argv[1]; stop = int(sys.argv[2]); n = ld(ref, 140)[158:258]
c0, c1 = 285, 445   # 멈춘 자리 띠 가운데 (카메라 x = 띠 가운데)
# 띠 오른쪽 끝 바로 옆 기둥 영역을 피하려고 띠 열만
bins = [(61, stop), (stop, stop + 4), (stop + 4, stop + 8), (stop + 8, stop + 16), (stop + 16, stop + 32), (stop + 32, 141)]
print(f"열 {c0}~{c1}, 멈춤 {stop}. 구간 [a,b) 의 프레임 간 |dY|")
print("          " + "  ".join(f"{a:>3}~{b - 1:<3}" for a, b in bins))
for t in sys.argv[3:]:
    d = {f: np.abs(ld(t, f)[158:258, c0:c1] - ld(t, f - 1)[158:258, c0:c1]).mean() for f in range(61, 141)}
    print(f"{t:9s} " + "  ".join(f"{np.mean([d[f] for f in range(a, b)]):7.3f}" for a, b in bins))
