# fana.py 와 같은 지표, 빠르게(반 해상도 탐색) + 프레임별·블록별·이동 속도별 값 저장 (out/<tag>.npz)
# 밝은 선 = 고역 에너지 중 Y > 110 픽셀만
import sys, os, numpy as np
from PIL import Image
L = np.array([0.2126, 0.7152, 0.0722])
A, B = int(os.environ.get("A", 80)), int(os.environ.get("B", 200))
R = int(os.environ.get("R", 14))
Y0, Y1, X0, X1 = (int(v) for v in os.environ.get("RECT", "64,608,64,1216").split(",")); BS = 32
def box(y, k):
    r = k // 2; p = np.pad(y, r, mode="edge"); c = np.pad(p.cumsum(0).cumsum(1), ((1, 0), (1, 0)))
    h, w = y.shape
    return (c[k:k + h, k:k + w] - c[:h, k:k + w] - c[k:k + h, :w] + c[:h, :w]) / (k * k)
def load(t, f): return np.asarray(Image.open(f"shots/{t}_{f}.png").convert("RGB"), np.float64) @ L
def blocks(a, bs):
    h, w = a.shape
    return a.reshape(h // bs, bs, w // bs, bs).sum((1, 3))
def half(a): return a.reshape(a.shape[0] // 2, 2, a.shape[1] // 2, 2).mean((1, 3))
nby, nbx = (Y1 - Y0) // BS, (X1 - X0) // BS
def run(t):
    prevY = load(t, A - 1)
    per = []; heat = np.zeros((2, nby, nbx)); heatd = np.zeros((2, nby, nbx)); rows = []
    for f in range(A, B + 1):
        Y = load(t, f)
        bl, blp = box(Y, 5), box(prevY, 5)
        hc, hp_ = half(bl), half(blp)
        cy0, cy1, cx0, cx1 = Y0 // 2, Y1 // 2, X0 // 2, X1 // 2
        cur = hc[cy0:cy1, cx0:cx1]
        best = np.full((nby, nbx), 1e18); bdx = np.zeros((nby, nbx), int); bdy = np.zeros((nby, nbx), int)
        for dy in range(-R, R + 1):
            for dx in range(-R, R + 1):
                sad = blocks(np.abs(cur - hp_[cy0 + dy:cy1 + dy, cx0 + dx:cx1 + dx]), BS // 2)
                m = sad < best; best[m] = sad[m]; bdx[m] = 2 * dx; bdy[m] = 2 * dy
        curF = bl[Y0:Y1, X0:X1]
        best2 = np.full((nby, nbx), 1e18); fdx = bdx.copy(); fdy = bdy.copy()
        for ey in (-1, 0, 1):
            for ex in (-1, 0, 1):
                for by in range(nby):
                    for bx in range(nbx):
                        y0 = Y0 + by * BS + bdy[by, bx] + ey; x0 = X0 + bx * BS + bdx[by, bx] + ex
                        s = np.abs(curF[by * BS:(by + 1) * BS, bx * BS:(bx + 1) * BS] - blp[y0:y0 + BS, x0:x0 + BS]).sum()
                        if s < best2[by, bx]: best2[by, bx] = s; fdx[by, bx] = bdx[by, bx] + ex; fdy[by, bx] = bdy[by, bx] + ey
        good = best2 <= np.percentile(best2, 70)
        hpc, hpp = np.maximum(Y - box(Y, 7), 0), np.maximum(prevY - box(prevY, 7), 0)
        fr = [f]
        for k, (h1, h0) in enumerate(((hpc, hpp), (hpc * (Y > 110), hpp * (prevY > 110)))):
            Ec = blocks(h1[Y0:Y1, X0:X1], BS); Ep = np.zeros_like(Ec)
            for by in range(nby):
                for bx in range(nbx):
                    y0 = Y0 + by * BS + fdy[by, bx]; x0 = X0 + bx * BS + fdx[by, bx]
                    Ep[by, bx] = h0[y0:y0 + BS, x0:x0 + BS].sum()
            d = np.abs(Ec - Ep) * good; m = 0.5 * (Ec + Ep) * good
            heat[k] += d; heatd[k] += m
            fr += [d.sum(), m.sum()]
            if k == 1:
                sp = np.hypot(fdx, fdy)
                for by, bx in zip(*np.nonzero(good)): rows.append((f, sp[by, bx], d[by, bx], m[by, bx]))
        per.append(fr)
        prevY = Y
    per = np.array(per); rows = np.array(rows)
    os.makedirs("out", exist_ok=True)
    np.savez(f"out/{t}_{A}_{B}_{os.environ.get('RECT','full').replace(',','-')}.npz", per=per, heat=heat, heatd=heatd, rows=rows)
    return per
for t in sys.argv[1:]:
    p = run(t)
    print(f"{t:10s} 깜빡임 모든 경계 {p[:,1].sum()/p[:,2].sum():.4f} · 밝은 선 {p[:,3].sum()/p[:,4].sum():.4f}   밝은 선 에너지/프레임 {p[:,4].mean():8.0f}", flush=True)
