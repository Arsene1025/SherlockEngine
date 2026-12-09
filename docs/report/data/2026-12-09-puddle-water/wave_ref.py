# 파동 기준 시뮬레이션 (CPU, numpy): RainWaveSimComputeShader 와 같은 식·같은 펄스. 웅덩이 벽은 없음 (링이 벽에 닿기 전까지만 비교).
# 출력: 걸음 30·60·90, 반감기 1·5 초에서 반지름 방향 평균 높이의 음·양 봉우리 (m).
import numpy as np, sys
N = 512; size = 16.0; cell = size / N; dt = 1.0 / 60.0; c = 0.5
minx, minz = -8.0, -12.0               # 펄스를 넣은 걸음 0 의 격자 (로그 TMPWAVE)
px, pz, r, depth = -2.7, -6.3, 0.12, 0.002
xs = minx + (np.arange(N) + 0.5) * cell; zs = minz + (np.arange(N) + 0.5) * cell
X, Z = np.meshgrid(xs, zs, indexing="xy")
d2 = (X - px) ** 2 + (Z - pz) ** 2
src = depth * (np.exp(-d2 / r**2) - 0.5 * np.exp(-0.5 * d2 / r**2)); src[d2 >= 18 * r * r] = 0
k = (c * dt / cell) ** 2
R = np.sqrt(d2)
def run(halflife, steps_list):
    d = 0.25 ** (dt / halflife)
    prev = np.zeros((N, N), np.float32); cur = np.zeros((N, N), np.float32)
    out = {}
    for n in range(1, max(steps_list) + 1):
        lap = np.zeros_like(cur)
        lap[1:-1, 1:-1] = cur[1:-1, :-2] + cur[1:-1, 2:] + cur[:-2, 1:-1] + cur[2:, 1:-1] - 4 * cur[1:-1, 1:-1]
        nxt = cur + d * (cur - prev) + k * lap
        if n == 1: nxt = nxt - src
        nxt[0, :] = nxt[-1, :] = nxt[:, 0] = nxt[:, -1] = 0
        prev, cur = cur, nxt.astype(np.float32)
        if n in steps_list: out[n] = cur.copy()
    return out
bins = np.arange(0, 1.4, 1.0 / 89.43)   # 화면 1 px 과 같은 폭
def prof(h):
    idx = np.digitize(R.ravel(), bins) - 1
    s = np.bincount(idx, h.ravel(), len(bins)); n = np.bincount(idx, minlength=len(bins))
    return bins + 0.5 / 89.43, np.where(n > 0, s / np.maximum(n, 1), 0)
for hl in (1.0, 5.0):
    res = run(hl, [30, 60, 90])
    for n, h in sorted(res.items()):
        x, p = prof(h); imin = int(np.argmin(p)); iout = imin + int(np.argmax(p[imin:]))
        print("hl=%g step %d: 음의 봉우리 r=%.4f m h=%.6f   바깥 양의 봉우리 r=%.4f m h=%.6f   max|h|=%.6f" % (hl, n, x[imin], p[imin], x[iout], p[iout], np.abs(h).max()))
