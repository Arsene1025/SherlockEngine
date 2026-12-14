# 깜빡임 지표: D 시점, TAA 켬, --frame-dt=0.0166667 로 프레임 40~48 을 따로 찍은 9 장 (shoot.sh 의 EA=40..48).
# 영역 = 프레임 40 에서 데칼 켬·끔이 5 이상 다른 픽셀을 7×7 로 넓힘 (전체 화면 x 270~300 띠 제외).
# 지표 = 연속 프레임 사이 |dY| (Y = Rec.709 휘도, 0~255) 의 영역 평균을 8 쌍 평균.
# 사용: python flicker.py <shots 폴더>   — fl_on_N.png (해석적 lod), fl_grad_N.png (SampleGrad 임시 셰이더), fl_off_N.png (--decals=0)
import sys, os
import numpy as np
from PIL import Image, ImageFilter
d = sys.argv[1] if len(sys.argv) > 1 else 'shots'
def Y(name):
    a = np.asarray(Image.open(os.path.join(d, name)).convert('RGB').crop((233, 72, 963, 515)), dtype=np.float32)
    return a @ np.array([0.2126, 0.7152, 0.0722], dtype=np.float32)
R = range(40, 49)
sets = {k: {f: Y(f'fl_{k}_{f}.png') for f in R} for k in ['on', 'grad', 'off']}
m = (np.abs(sets['on'][40] - sets['off'][40]) > 5).astype(np.uint8) * 255
mask = np.asarray(Image.fromarray(m).filter(ImageFilter.MaxFilter(7))) > 0
mask[:, 270 - 233:300 - 233] = False
print('mask px', int(mask.sum()))
for k, label in [('on', 'analytic'), ('grad', 'samplegrad'), ('off', 'decals=0')]:
    s = sets[k]
    print(label, round(float(np.mean([np.abs(s[f + 1] - s[f])[mask].mean() for f in range(40, 48)])), 4))
