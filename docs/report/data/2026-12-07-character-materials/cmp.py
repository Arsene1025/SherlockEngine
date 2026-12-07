import sys, glob, os
import numpy as np
from PIL import Image
a, b = sys.argv[1], sys.argv[2]
# scene view region (233,72)-(963,515); mask x 270..300 of full screen
for f in sorted(glob.glob(os.path.join(a, '*.png'))):
    n = os.path.basename(f)
    g = os.path.join(b, n)
    if not os.path.exists(g): print(n, 'missing'); continue
    A = np.asarray(Image.open(f).convert('RGB')).astype(int); B = np.asarray(Image.open(g).convert('RGB')).astype(int)
    if A.shape != B.shape: print(n, 'shape', A.shape, B.shape); continue
    A = A[72:515, 233:963].copy(); B = B[72:515, 233:963].copy()
    A[:, 270-233:300-233] = 0; B[:, 270-233:300-233] = 0
    d = np.abs(A - B).max(axis=2)
    print(f"{n:32s} px={int((d>0).sum()):7d} max={int(d.max())}")
