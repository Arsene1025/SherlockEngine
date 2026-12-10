import os, numpy as np
from PIL import Image
d="shots"; VIEW=(270,95,663,342)
def Y(n):
    a=np.asarray(Image.open(os.path.join(d,n+".png")).convert("RGB").crop(VIEW),dtype=np.float64); return a@np.array([0.2126,0.7152,0.0722])
def sharp(y): return float(np.mean(np.abs(np.diff(y,axis=0)))+np.mean(np.abs(np.diff(y,axis=1))))
for label in ("slow","fast"):
    off=Y(f"motion_{label}_off")
    best=min((np.abs(Y(f"pose_{label}_{n}_off")-off).mean(),n) for n in (57,58,59))
    print(f"{label}: 끝 자리 = {best[1]} 걸음 (끔 화면 차 {best[0]:.4f})")
    ref=Y(f"pose_{label}_{best[1]}_ref")
    print(f"   기준(정지 수렴 TAA) 선명도 {sharp(ref):.2f}")
    for n in ["fixed","adaptive","adaptive_sp2","adaptive_sp1"]:
        y=Y(f"motion_{label}_{n}")
        print(f"   {n:14s} 기준과의 평균|dY| {np.abs(y-ref).mean():6.3f}  >8 {(np.abs(y-ref)>8).mean()*100:5.2f}%  선명도 {sharp(y):5.2f}")
