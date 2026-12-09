# waves.sh 결과의 p60 (반감기 1) 단면을 wave_ref.py 의 CPU 기준과 비교. usage: python wave_cmp.py <waves.sh 출력 폴더>
import numpy as np, sys
sys.argv = ["x", sys.argv[1] if len(sys.argv) > 1 else "s3"]
exec(open("wave_measure.py", encoding="utf-8").read().split("res = {}")[0])
import importlib.util
spec = importlib.util.spec_from_file_location("ref", "wave_ref.py")
src = open("wave_ref.py", encoding="utf-8").read().split("for hl in")[0]
g = {}; exec(src, g)
ref = g["run"](1.0, [60])[60]
xr, pr = g["prof"](ref)
h = height("p60"); cx, cy, xg, pg = profile(h)
for i in range(0, 100, 4):
    print("r=%.3f m  GPU %+.6f   CPU %+.6f" % (xg[i] / pxm, pg[i], np.interp(xg[i] / pxm, xr, pr)))
