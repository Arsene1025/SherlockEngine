# checks.sh 결과 비교. 씬 뷰 (232,71) 732×445. usage: python checks_cmp.py <out dir>
import sys, os
import numpy as np
from PIL import Image
D = sys.argv[1]
def load(n): return np.asarray(Image.open(os.path.join(D, n + ".png")).convert("RGB")).astype(int)[71:516, 232:964]
def diff(a, b, mask=None):
    d = np.abs(load(a) - load(b)).max(axis=2)
    if mask is not None: d = d[mask]
    return "px %d max %d" % ((d > 0).sum(), d.max() if d.size else 0)
print("백엔드 (파동 시점)     ", diff("be_d3d11", "be_d3d12"))
print("백엔드 (메인 시점)     ", diff("be_main_d3d11", "be_main_d3d12"))
print("재현성 frame 120       ", diff("rep_a", "rep_b"))
v = load("ssr_v24")
print("SSR 켬/끔 전체         ", diff("ssr_on", "ssr_off"))
print("  대상 밖 (G = 0)      ", diff("ssr_on", "ssr_off", v[:, :, 1] == 0), " 픽셀 수", (v[:, :, 1] == 0).sum())
print("  신뢰도 0 (R = 0)     ", diff("ssr_on", "ssr_off", v[:, :, 0] == 0), " 픽셀 수", (v[:, :, 0] == 0).sum())
print("포워드 SSR 켬/끔       ", diff("fwd_on", "fwd_off"))
