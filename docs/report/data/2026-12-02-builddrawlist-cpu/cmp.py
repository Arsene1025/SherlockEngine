# usage: cmp.py a.png b.png [x0 y0 x1 y1]  -> diff pixel count (scene view crop by default, masks x 270-300 band of full screen)
import sys
from PIL import Image, ImageChops
a=Image.open(sys.argv[1]).convert('RGB'); b=Image.open(sys.argv[2]).convert('RGB')
if a.size!=b.size: print('size differ',a.size,b.size); sys.exit()
box=tuple(map(int,sys.argv[3:7])) if len(sys.argv)>=7 else (233,72,963,515)
d=ImageChops.difference(a,b).crop(box)
px=d.load(); w,h=d.size; n=0; mx=0
for y in range(h):
    for x in range(w):
        X=x+box[0]
        if 270<=X<=300: continue
        v=max(px[x,y]); 
        if v>0: n+=1; mx=max(mx,v)
print(f'{sys.argv[1].split("/")[-1]} vs {sys.argv[2].split("/")[-1]}: diff={n} max={mx}')
