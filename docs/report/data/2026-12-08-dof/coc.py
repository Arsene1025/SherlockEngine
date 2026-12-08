# 디버그 뷰 23 스크린샷에서 눈금 기둥의 CoC 반경을 읽어 얇은 렌즈 식과 비교 (dof-record 5.2).
import sys, math
import numpy as np
from PIL import Image
# usage: measure_coc.py <png> [fstop] [focus] [fovdeg] [viewH] [maxRadius720]
png=sys.argv[1]; N=float(sys.argv[2]) if len(sys.argv)>2 else 1.4; S=float(sys.argv[3]) if len(sys.argv)>3 else 4.0
fov=float(sys.argv[4]) if len(sys.argv)>4 else 20.0; H=float(sys.argv[5]) if len(sys.argv)>5 else 445.0; mr=float(sys.argv[6]) if len(sys.argv)>6 else 16.0
img=np.asarray(Image.open(png).convert('RGB')).astype(float)/255.0
lin=np.where(img<=0.04045, img/12.92, ((img+0.055)/1.055)**2.4)
sensor=0.024; f=0.5*sensor/math.tan(math.radians(fov)/2); A=f/N; cap=mr*H/720
def coc(d): return max(-cap,min(cap,0.5*A*f*(d-S)/(d*(S-f))*H/sensor))
# crop-space (x,y) sample points (crop origin 233,72) for pillar faces at screen centre height
pts={'1m':(70,300,0.975),'2m':(180,300,1.975),'4m':(272,300,3.975),'8m':(475,300,7.975),'16m':(567,200,15.975),'32m':(658,200,31.975)}
print(f"f={f*1000:.1f}mm A={A*1000:.2f}mm cap={cap:.2f}px H={H}")
for k,(x,y,d) in pts.items():
    p=lin[72+y-2:72+y+3,233+x-2:233+x+3]
    r=np.median(p[...,0])*64; b=np.median(p[...,2])*64; g=np.median(p[...,1])
    meas=b-r
    print(f"{k:4s} expected {coc(d):+7.3f}  measured {meas:+7.3f} (R {r:.3f} B {b:.3f} G {g:.3f})  diff {meas-coc(d):+.3f}")
