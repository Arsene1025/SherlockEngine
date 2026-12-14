# 이동 중 가는 띠 깜빡임 (Tsr 맵 가로 발광 띠 10 줄). python mana.py <축 x|y> <TAA 끔 태그> 태그...
#   x 이동(띠와 나란히): 띠마다 행 창(±3) 안 (밝기 − 바깥 배경) 의 열별 합 = 띠 에너지 E(t, c). 띠 한가운데 열만 (양 끝 10 px 뺌)
#   y 이동(띠와 수직): 모든 띠를 덮는 큰 행 창 안 열별 합 (배경 = 벽 중앙값)
#   보존 = 평균 E / TAA 끔 평균 E, 깜빡임 = 평균 |E(t,c) − E(t−1,c)| / TAA 끔 평균 E, 구슬 = 평균 |E(t,c) − E(t,c+1)| / TAA 끔 평균 E
#   잔상 = 띠 오른쪽 끝 바깥 3~30 px (이동 방향 뒤쪽) 의 (밝기 − 배경) 합 / TAA 끔 띠 1 열 에너지  (x 이동만)
import os, sys, numpy as np
from PIL import Image
S = os.path.join(os.path.dirname(os.path.abspath(__file__)), "shots")
BOX = (233, 72, 963, 515); L = np.array([0.2126, 0.7152, 0.0722]); FR = range(60, 92)
def load(t): return np.stack([np.asarray(Image.open(os.path.join(S, f"{t}_{f}.png")).convert("RGB").crop(BOX), np.float64) @ L for f in FR])
ax, ref = sys.argv[1], sys.argv[2]
R = load(ref); T, H, W = R.shape
out = []
if ax == "x":
    # 띠 행 (Tsr 맵 계산값: 벽 z=14 에서 1 px = 0.023 m, 카메라 y 1.6): (행 시작, 끝, 색, 두께 m). TAA 끔은 0.52·0.78 px 띠를
    # 한 번도 표본으로 못 잡는 행이 있어 TAA 끔 에너지를 기준으로 쓸 수 없음 → 기준 = 두께(px) × (TAA 끔 가장 굵은 같은 색 띠의 최대 밝기 − 벽)
    bands = [(164, 164, "W", .008), (173, 173, "C", .008), (184, 185, "W", .012), (192, 193, "C", .012), (203, 204, "W", .018),
             (212, 212, "C", .018), (223, 223, "W", .025), (232, 232, "C", .025), (242, 243, "W", .04), (251, 252, "C", .04)]
    wall = np.median(R[0][100:150, 200:500])
    peak = {"W": np.percentile(R[:, 241:245, :], 99.9) - wall, "C": np.percentile(R[:, 250:254, :], 99.9) - wall}
    def bandE(Y, r0, r1):
        win = Y[:, r0 - 3:r1 + 4, :]; bg = np.median(np.concatenate([Y[:, r0 - 6:r0 - 3, :], Y[:, r1 + 4:r1 + 7, :]], 1), 1)
        return (win - bg[:, None, :]).sum(1)
    def cols(Er):
        m = Er > 0.5 * np.median(Er[Er > np.percentile(Er, 90)])
        ok = np.zeros_like(m)
        for t in range(T):
            c = np.where(m[t])[0]
            if len(c) == 0: continue
            runs = np.split(c, np.where(np.diff(c) > 3)[0] + 1); c = max(runs, key=len)
            if len(c) > 40: ok[t, c.min() + 10:c.max() - 9] = True
        return ok
    print(f"띠 {len(bands)} 개, 최대 밝기 {peak}")
    thickW = bandE(R, 242, 243); mref = cols(thickW)
    refE = [bandE(R, a, b) for a, b, _, _ in bands]; masks = [mref for _ in bands]
    for tag in sys.argv[3:]:
        Y = R if tag == ref else load(tag); res = []
        for (a, b, col, th), Er, m in zip(bands, refE, masks):
            E = bandE(Y, a, b); n = th / 0.023 * peak[col]
            mm = m[1:] & m[:-1]; mc = m[:, 1:] & m[:, :-1]
            keep = E[m].mean() / n; flick = np.abs(E[1:] - E[:-1])[mm].mean() / n; bead = np.abs(E[:, 1:] - E[:, :-1])[mc].mean() / n
            # 잔상: 띠 끝(TAA 끔 기준 열 끝) 오른쪽 3~30 px
            gh = []
            for t in range(T):
                c = np.where(m[t])[0]
                if len(c) == 0: continue
                end = c.max() + 10   # m 은 끝을 10 px 깎았음
                if end + 31 >= W: continue
                gh.append(np.clip(E[t, end + 3:end + 31], 0, None).sum() / n)
            res.append((keep, flick, bead, np.mean(gh) if gh else np.nan))
        res = np.array(res)
        thin = res[[0, 1, 2, 3]].mean(0)   # 가장 가는 두 굵기 (흰·청록 0.35·0.52 px)
        allb = res.mean(0)
        out.append(tag)
        print(f"{tag:14s} 전체 보존 {allb[0]:.3f} 깜빡임 {allb[1]:.3f} 구슬 {allb[2]:.3f} 잔상 {allb[3]:.3f} | 가는 넷 보존 {thin[0]:.3f} 깜빡임 {thin[1]:.3f} 구슬 {thin[2]:.3f}")
else:
    # y 이동(띠와 수직): 띠가 프레임마다 아래로 움직임. 프레임마다 TAA 끔 화면의 행 밝기 윤곽을 기준 윤곽(가로 띠 10 줄 계산 행)에
    # 맞춰 행 이동량 s(t) 를 찾고, 띠마다 (행+s) ±3 창 − 바로 바깥 ±4..5 행 배경의 열별 합을 띠 에너지로 씀. 열 = 띠 가운데 300~430
    bands = [(164, 164, "W", .008), (173, 173, "C", .008), (184, 185, "W", .012), (192, 193, "C", .012), (203, 204, "W", .018),
             (212, 212, "C", .018), (223, 223, "W", .025), (232, 232, "C", .025), (242, 243, "W", .04), (251, 252, "C", .04)]
    tmpl = np.zeros(H)
    for a, b, _, th in bands: tmpl[a:b + 1] = th
    def shifts(Y):
        out = []
        for t in range(T):
            prof = Y[t, :, 300:430].mean(1); prof = prof - np.median(prof[60:380])
            best = max(range(-90, 91), key=lambda k: np.dot(np.roll(tmpl, k)[60:400], prof[60:400]))
            out.append(best)
        return np.array(out)
    PX = float(os.environ["PX"]); src = load(os.environ["SHIFT"])
    raw = shifts(src); c = np.median(raw - (np.arange(T) - 16) * PX)
    sh = np.round(c + (np.arange(T) - 16) * PX).astype(int)
    print(f"행 이동 맞춤: 원래 {raw[:3]}..{raw[-3:]} → 직선 {sh[0]}..{sh[-1]}, 직선과 다른 프레임 {(np.abs(raw - sh) > 1).sum()}")
    wall = np.median(R[:, 100:150, 300:430])
    peak = {"W": np.percentile([R[t, 241 + sh[t]:245 + sh[t], 300:430] for t in range(T)], 99.9) - wall,
            "C": np.percentile([R[t, 250 + sh[t]:254 + sh[t], 300:430] for t in range(T)], 99.9) - wall}
    print(f"행 이동 {sh[0]} → {sh[-1]}, 최대 밝기 {peak}")
    def bandE(Y, a, b):
        E = []
        for t in range(T):
            r0, r1 = a + sh[t], b + sh[t]
            win = Y[t, r0 - 3:r1 + 4, 300:430]; bg = np.median(np.concatenate([Y[t, r0 - 5:r0 - 3, 300:430], Y[t, r1 + 4:r1 + 6, 300:430]], 0), 0)
            E.append((win - bg[None, :]).sum(0))
        return np.array(E)
    for tag in sys.argv[3:]:
        Y = R if tag == ref else load(tag); res = []
        for a, b, col, th in bands:
            E = bandE(Y, a, b); n = th / 0.023 * peak[col]
            res.append((E.mean() / n, np.abs(E[1:] - E[:-1]).mean() / n, np.abs(E[:, 1:] - E[:, :-1]).mean() / n))
        res = np.array(res); thin = res[:4].mean(0); allb = res.mean(0)
        print(f"{tag:14s} 전체 보존 {allb[0]:.3f} 깜빡임 {allb[1]:.3f} 구슬 {allb[2]:.3f} | 가는 넷 보존 {thin[0]:.3f} 깜빡임 {thin[1]:.3f} 구슬 {thin[2]:.3f}")
