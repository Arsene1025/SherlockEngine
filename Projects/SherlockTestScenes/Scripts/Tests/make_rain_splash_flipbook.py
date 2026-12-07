"""비 튐 플립북 아틀라스 생성기 (Rain::splashMode = 1 이 쓰는 Assets/Textures/RainSplash/RainSplashFlipbook.png).

    python make_rain_splash_flipbook.py [미리보기 폴더]

아틀라스 배치 (8 × 8 칸, 변형 4 × 16 프레임, 칸 안 바닥선) 는 Shaders/RainSplashVertexShader.hlsl 의 kFlip* 와 같아야 함.

빗방울이 젖은 면에 떨어질 때의 왕관 튐을 옆에서 조금 내려다본 모습 (15°) 으로 그려 아틀라스 PNG 로 저장한다.
변형 VARIANTS 개 × 프레임 FRAMES 장, 셀 CELL px. 값은 밝기 (가산 블렌드용) — RGB = A = 밝기, 선형.

모델 (단위: 왕관 최대 반지름 ≈ 1, 시간 τ = 0..1 = 튐 한 번):
  - 왕관 벽: 바깥으로 벌어진 얇은 원통 면. 반지름 R(τ) 은 √τ 로 퍼지고 높이 H(τ) 는 τ≈0.3 에 최대였다가 무너짐.
    면 위에 고르게 점을 찍어 투영하면 옆에서 비스듬히 보이는 가장자리에 점이 몰려 저절로 밝아짐 (얇은 물막의 프레넬 비슷).
  - 테두리: 벽 윗단의 굵은 띠 + 손가락 (jet) N 개. 손가락 끝 물방울이 τ_k 에 떨어져 나가 포물선으로 날아감.
  - 초기 분무: τ < 0.12 에 낮은 각도로 빠르게 퍼지는 작은 물방울.
  - 바닥 물결: 바닥에 퍼지는 얇은 고리 (희미하게).
  - 프레임마다 SUBSTEPS 번 시간을 나눠 그려 평균 (모션 블러).
"""
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

CELL = 128          # 셀 한 변 (px)
SS = 4              # 슈퍼샘플 배율
FRAMES = 16         # 변형 하나의 프레임 수
VARIANTS = 4        # 변형 수
COLS = 8            # 아틀라스 열 수 (변형 하나 = 2 줄)
SUBSTEPS = 6        # 모션 블러 시간 샘플
ELEVATION = math.radians(15.0)
# 셀이 덮는 화면 범위 (왕관 반지름 단위). 바닥 중심 = (0, 0), 셀 아래쪽 15 % 에 둠
EXTENT_X = (-1.6, 1.6)
EXTENT_Y = (-0.45, 2.75)
GRAVITY = 14.0      # 정규화 시간 단위의 중력


def project(x, y, z):
    """월드 (x 오른쪽, y 위, z 안쪽) → 화면 (u, v). 카메라가 15° 위에서 내려다봄."""
    v = y * math.cos(ELEVATION) + z * math.sin(ELEVATION)
    depth = -y * math.sin(ELEVATION) + z * math.cos(ELEVATION)
    return x, v, depth


def splat(buffer, u, v, weight):
    """점들을 버퍼에 쌍선형으로 더함."""
    size = buffer.shape[0]
    px = (u - EXTENT_X[0]) / (EXTENT_X[1] - EXTENT_X[0]) * size - 0.5
    py = (EXTENT_Y[1] - v) / (EXTENT_Y[1] - EXTENT_Y[0]) * size - 0.5
    x0 = np.floor(px).astype(np.int64)
    y0 = np.floor(py).astype(np.int64)
    fx = px - x0
    fy = py - y0
    flat = buffer.reshape(-1)
    for dx, dy, w in ((0, 0, (1 - fx) * (1 - fy)), (1, 0, fx * (1 - fy)), (0, 1, (1 - fx) * fy), (1, 1, fx * fy)):
        xi = x0 + dx
        yi = y0 + dy
        ok = (xi >= 0) & (xi < size) & (yi >= 0) & (yi < size)
        flat += np.bincount((yi[ok] * size + xi[ok]), weights=(weight * w)[ok], minlength=size * size)


def gaussian_blur(image, sigma):
    if sigma <= 0.0:
        return image
    radius = int(math.ceil(3.0 * sigma))
    k = np.exp(-0.5 * (np.arange(-radius, radius + 1) / sigma) ** 2)
    k /= k.sum()
    padded = np.pad(image, radius, mode="constant")
    tmp = np.zeros_like(padded)
    for i, w in enumerate(k):
        tmp[:, radius:-radius] += w * padded[:, i:i + padded.shape[1] - 2 * radius]
    out = np.zeros_like(padded)
    for i, w in enumerate(k):
        out[radius:-radius, :] += w * tmp[i:i + padded.shape[0] - 2 * radius, :]
    return out[radius:-radius, radius:-radius]


def smoothstep(a, b, x):
    t = np.clip((x - a) / (b - a), 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


class Splash:
    def __init__(self, seed):
        rng = np.random.default_rng(seed)
        self.rng = rng
        self.peak = rng.uniform(0.26, 0.34)            # 왕관이 가장 높은 τ
        self.height = rng.uniform(0.95, 1.25)          # 최대 높이
        self.flare = rng.uniform(0.28, 0.48)           # 위로 갈수록 벌어지는 정도
        self.spin = rng.uniform(0, 2 * math.pi)
        # 벽 높이의 물결 무늬 (테두리가 매끈한 원이 아니게)
        self.harmonics = [(int(n), rng.uniform(0.04, 0.10), rng.uniform(0, 2 * math.pi)) for n in rng.integers(3, 9, size=3)]
        # 손가락
        n = int(rng.integers(11, 17))
        base = np.sort((np.arange(n) + rng.uniform(-0.3, 0.3, n)) / n * 2 * math.pi + self.spin)
        self.jet_theta = base
        self.jet_len = rng.uniform(0.18, 0.40, n)
        self.jet_detach = rng.uniform(0.24, 0.46, n)    # 끝 물방울이 떨어지는 τ
        self.jet_vr = rng.uniform(0.15, 0.6, n)        # 떨어진 물방울의 바깥 속도
        self.jet_vy = rng.uniform(1.2, 3.2, n)          # 위 속도
        self.jet_size = rng.uniform(0.8, 1.3, n)
        self.jet_second = rng.uniform(0, 1, n) < 0.45  # 두 번째 (작은) 물방울을 내는 손가락
        # 초기 분무
        m = 40
        self.spray_theta = rng.uniform(0, 2 * math.pi, m)
        self.spray_t0 = rng.uniform(0.0, 0.08, m)
        self.spray_vr = rng.uniform(2.0, 3.8, m)
        self.spray_vy = rng.uniform(0.8, 2.2, m)
        self.spray_size = rng.uniform(0.4, 0.8, m)

    def radius(self, t):
        return 0.20 + 0.70 * math.sqrt(max(t, 0.0))

    def crown_height(self, t):
        p = self.peak
        if t <= 0.0:
            return 0.0
        h = self.height * (t / p) * math.exp(1.0 - t / p)   # 0 에서 오르다가 p 에서 최대, 그 뒤 천천히 내려감
        return h * (1.0 - smoothstep(0.55, 1.0, t))          # 마지막엔 바닥으로 무너짐

    def wall_height_at(self, theta, t):
        h = self.crown_height(t)
        mod = 1.0
        for n, a, ph in self.harmonics:
            mod = mod + a * np.sin(n * theta + ph)
        return h * mod

    def sample(self, t):
        """시각 t 의 점들: (벽 점들, 물방울 점들). 각각 (u, v, 무게)."""
        sheet_u, sheet_v, sheet_w = [], [], []
        drop_u, drop_v, drop_w = [], [], []
        R = self.radius(t)
        thin = (1.0 - smoothstep(0.35, 1.0, t)) ** 1.3 * smoothstep(0.0, 0.05, t)   # 물막이 얇아지며 흐려짐

        # --- 왕관 벽 ---
        if thin > 1e-3:
            nt, ns = 900, 36
            theta = np.linspace(0, 2 * math.pi, nt, endpoint=False) + self.rng.uniform(0, 2 * math.pi / nt)
            s = (np.arange(ns) + 0.5) / ns
            T, S = np.meshgrid(theta, s)
            H = self.wall_height_at(T, t)
            r = R + S * H * self.flare
            y = S * H
            x = r * np.cos(T)
            z = r * np.sin(T)
            u, v, _ = project(x, y, z)
            # 위로 갈수록 물막이 얇아짐 (밑동이 두껍고 밝음), 맨 위는 테두리에서 다시 밝아짐
            w = (0.35 + 0.65 * smoothstep(0.0, 0.25, S)) * thin
            sheet_u.append(u.ravel()); sheet_v.append(v.ravel()); sheet_w.append((w / (nt * ns) * 900.0).ravel())

            # 테두리 띠 (굵은 물줄기)
            nr = 1400
            th = np.linspace(0, 2 * math.pi, nr, endpoint=False)
            Hr = self.wall_height_at(th, t)
            rr = R + Hr * self.flare
            u, v, _ = project(rr * np.cos(th), Hr, rr * np.sin(th))
            drop_u.append(u); drop_v.append(v); drop_w.append(np.full(nr, 2.4 * thin / nr * 900.0 / 36.0))

        # --- 손가락과 끝 물방울 ---
        for k in range(len(self.jet_theta)):
            th = self.jet_theta[k]
            td = self.jet_detach[k]
            grow = smoothstep(0.08, td, t)
            Hk = float(self.wall_height_at(np.array([th]), t)[0])
            Rk = R + Hk * self.flare
            if t < td + 0.12:
                # 손가락: 테두리에서 바깥 위로 뻗은 선. 떨어진 뒤에는 짧아짐
                length = self.jet_len[k] * grow * (1.0 - smoothstep(td, td + 0.12, t))
                if length > 1e-3:
                    nl = 24
                    a = np.linspace(0, 1, nl)
                    lean = 0.55
                    x = (Rk + a * length * lean) * math.cos(th)
                    z = (Rk + a * length * lean) * math.sin(th)
                    y = Hk + a * length
                    u, v, _ = project(x, y, z)
                    drop_u.append(u); drop_v.append(v); drop_w.append(np.full(nl, 0.9 * thin + 0.3) * 1.6 / nl * 6)
                if t < td:
                    # 끝에 달린 물방울
                    length = self.jet_len[k] * grow
                    x = (Rk + length * 0.55) * math.cos(th)
                    z = (Rk + length * 0.55) * math.sin(th)
                    y = Hk + length
                    u, v, _ = project(np.array([x]), np.array([y]), np.array([z]))
                    drop_u.append(u); drop_v.append(v); drop_w.append(np.array([1.5 * self.jet_size[k] * grow]))
            if t >= td:
                # 떨어져 나간 물방울: 떨어진 자리에서 포물선
                Rd = self.radius(td)
                Hd = float(self.wall_height_at(np.array([th]), td)[0])
                x0 = Rd + Hd * self.flare + self.jet_len[k] * 0.55
                y0 = Hd + self.jet_len[k]
                dt = t - td
                drops = [(1.0, self.jet_vr[k], self.jet_vy[k], self.jet_size[k])]
                if self.jet_second[k]:
                    drops.append((0.55, self.jet_vr[k] * 0.8, self.jet_vy[k] * 0.75, self.jet_size[k] * 0.6))
                for scale, vr, vy, size in drops:
                    rad = x0 + vr * dt
                    y = y0 + vy * dt - 0.5 * GRAVITY * dt * dt
                    if y <= 0.0:
                        continue
                    u, v, _ = project(np.array([rad * math.cos(th)]), np.array([y]), np.array([rad * math.sin(th)]))
                    drop_u.append(u); drop_v.append(v); drop_w.append(np.array([1.5 * size * scale]))

        # --- 초기 분무 ---
        for i in range(len(self.spray_theta)):
            dt = t - self.spray_t0[i]
            if dt <= 0.0:
                continue
            rad = 0.2 + self.spray_vr[i] * dt
            y = self.spray_vy[i] * dt - 0.5 * GRAVITY * 1.6 * dt * dt
            if y <= 0.0 or rad > 1.55:
                continue
            th = self.spray_theta[i]
            u, v, _ = project(np.array([rad * math.cos(th)]), np.array([y]), np.array([rad * math.sin(th)]))
            drop_u.append(u); drop_v.append(v); drop_w.append(np.array([0.9 * self.spray_size[i] * (1.0 - smoothstep(0.1, 0.3, t))]))

        # --- 바닥 물결 고리 ---
        ring = smoothstep(0.0, 0.1, t) * (1.0 - smoothstep(0.5, 1.0, t))
        if ring > 1e-3:
            nr = 900
            th = np.linspace(0, 2 * math.pi, nr, endpoint=False)
            rr = R * 1.08 + 0.25 * t
            u, v, _ = project(rr * np.cos(th), np.zeros(nr), rr * np.sin(th))
            sheet_u.append(u); sheet_v.append(v); sheet_w.append(np.full(nr, 0.10 * ring))

        def cat(a):
            return np.concatenate(a) if a else np.zeros(0)
        return (cat(sheet_u), cat(sheet_v), cat(sheet_w)), (cat(drop_u), cat(drop_v), cat(drop_w))


def render_variant(seed):
    splash = Splash(seed)
    size = CELL * SS
    frames = []
    for f in range(FRAMES):
        sheet = np.zeros((size, size), np.float64)
        drops = np.zeros((size, size), np.float64)
        for s in range(SUBSTEPS):
            t = (f + (s + 0.5) / SUBSTEPS) / FRAMES
            (su, sv, sw), (du, dv, dw) = splash.sample(t)
            splat(sheet, su, sv, sw / SUBSTEPS)
            edge = smoothstep(0.0, 0.15, np.minimum(du - EXTENT_X[0], EXTENT_X[1] - du))
            splat(drops, du, dv, dw * edge / SUBSTEPS)
        image = gaussian_blur(sheet, 1.2 * SS / 2) * 0.020 + gaussian_blur(drops, 1.0 * SS) * 0.11
        # 슈퍼샘플을 줄임
        image = image.reshape(CELL, SS, CELL, SS).mean(axis=(1, 3))
        frames.append(image)
    return frames


def main():
    out_dir = Path(__file__).resolve().parents[2] / "Assets" / "Textures" / "RainSplash"
    out_dir.mkdir(parents=True, exist_ok=True)
    preview_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else None
    variants = [render_variant(1000 + v * 17) for v in range(VARIANTS)]
    # 톤: 1 − exp(−k x) 로 눌러서 0..1. k 는 모든 프레임의 99.9 백분위가 0.9 쯤 되게
    allv = np.concatenate([f.ravel() for fr in variants for f in fr])
    p = np.percentile(allv[allv > 1e-4], 99.9)
    k = -math.log(1.0 - 0.9) / max(p, 1e-6)
    rows = (VARIANTS * FRAMES + COLS - 1) // COLS
    atlas = np.zeros((rows * CELL, COLS * CELL), np.float64)
    for vi, fr in enumerate(variants):
        for fi, img in enumerate(fr):
            idx = vi * FRAMES + fi
            r, c = divmod(idx, COLS)
            atlas[r * CELL:(r + 1) * CELL, c * CELL:(c + 1) * CELL] = 1.0 - np.exp(-k * img)
    a8 = np.clip(atlas * 255.0 + 0.5, 0, 255).astype(np.uint8)
    rgba = np.dstack([a8, a8, a8, a8])
    Image.fromarray(rgba, "RGBA").save(out_dir / "RainSplashFlipbook.png")
    print("atlas", out_dir / "RainSplashFlipbook.png")
    if preview_dir is None:
        return
    preview_dir.mkdir(parents=True, exist_ok=True)

    # 미리보기: 변형 넷을 나란히 재생하는 GIF (어두운 배경, 2 배) + 프레임 시트
    bg = np.array([28, 32, 40], np.float64)
    gif = []
    for fi in range(FRAMES):
        tiles = []
        for vi in range(VARIANTS):
            idx = vi * FRAMES + fi
            r, c = divmod(idx, COLS)
            cell = atlas[r * CELL:(r + 1) * CELL, c * CELL:(c + 1) * CELL]
            rgb = bg[None, None, :] + cell[..., None] * np.array([210, 220, 235])
            tiles.append(np.clip(rgb, 0, 255).astype(np.uint8))
        strip = np.concatenate(tiles, axis=1)
        im = Image.fromarray(strip, "RGB").resize((strip.shape[1] * 2, strip.shape[0] * 2), Image.NEAREST)
        gif.append(im)
    gif[0].save(preview_dir / "preview.gif", save_all=True, append_images=gif[1:], duration=60, loop=0)
    sheet_rgb = np.clip(bg[None, None, :] + atlas[..., None] * np.array([210, 220, 235]), 0, 255).astype(np.uint8)
    Image.fromarray(sheet_rgb, "RGB").save(preview_dir / "sheet_preview.png")


if __name__ == "__main__":
    main()
