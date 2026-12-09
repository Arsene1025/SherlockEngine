# SSR 반사 위치·반사 세기 (계획 5장). PuddleWater.json 의 임시 사본(물결·파동 끔, 톤 매핑 끔, 노출 0.15, IBL 세기 0)을 만들어
# 메인 시점에서 SSR 켬/끔을 찍고, 표지 기둥 꼭대기의 거울상 (x, −2, z) 를 카메라로 투영한 화면 위치와 반사가 끝나는 위치를 비교함.
# 세기: IBL 0 이면 끔 = 바닥 자신의 빛, 켬 = 그 위에 S·W·ao. (켬 − 끔) / 기둥 색 = W·ao 를 Schlick F (F0 0.04) 와 비교.
# usage: python ssr_check.py <출력 폴더> [exe] [플래그…]
import json, math, os, subprocess, sys
import numpy as np
from PIL import Image

ROOT = r"C:\Users\User\Desktop\SherlockEngine"
PROJ = ROOT + r"\Projects\SherlockTestScenes\SherlockTestScenes.sherlock"
SCENES = ROOT + r"\Projects\SherlockTestScenes\Assets\Scenes"
OUT = os.path.abspath(sys.argv[1]); os.makedirs(OUT, exist_ok=True)
EXE = sys.argv[2] if len(sys.argv) > 2 else ROOT + r"\x64\Debug\SherlockEditor.exe"
# 시점: 기둥 여섯과 그 거울상 끝이 모두 화면 안에 들도록 뒤로 물러나 fovY 60 도 (메인 시점은 가까운 기둥의 반사 끝이 화면 밖)
EYE = np.array([0.0, 1.2, -9.0]); TARGET = np.array([0.0, 0.2, 6.0]); FOV = math.radians(60.0)
CAM = "--cam-look=0,1.2,-9;0,0.2,6"
PILLARS = [((-2.0, 1.0), (6.0, 1.2, 1.0)), ((2.0, 3.0), (1.0, 5.0, 1.5)), ((-2.5, 6.0), (1.2, 2.0, 6.0)),
           ((2.5, 8.0), (5.0, 4.5, 0.8)), ((-3.0, 11.0), (4.0, 1.0, 5.0)), ((3.0, 12.0), (1.0, 4.5, 4.5))]
HALF = 0.1                         # 기둥 반폭 (0.2 m)
BOTTOM = 71 + 445                  # 씬 뷰 아래 끝 (이미지 줄)
VIEW_W, VIEW_H = 732, 445          # 씬 뷰 텍스처 (로그 "씬 뷰 텍스처")
EXPOSURE = 0.15
EXTRA = sys.argv[3:]               # 덧붙일 플래그 (예: --ssr-steps=96)

def make_scene():
    s = json.load(open(os.path.join(SCENES, "PuddleWater.json"), encoding="utf-8-sig"))
    s["environment"].update(toneMapping=False, exposure=EXPOSURE, iblIntensity=0.0)
    rains = [c for o in s["objects"] for c in o.get("components", []) if c.get("type") == "Rain"]
    assert len(rains) == 1, "Rain 컴포넌트를 못 찾음"
    rains[0].update(ripples=False, waves=False, puddles=1.0)
    # 캐릭터는 옆으로 치움 (기둥 둘을 가림). 자식은 부모를 따라감
    roots = [o for o in s["objects"] if o.get("name", "").startswith("MasterChief") and "parent" not in o]
    assert len(roots) == 1, "캐릭터 루트를 못 찾음"
    roots[0]["position"] = [20.0, 0.0, 3.0]
    path = os.path.join(SCENES, "PuddleWaterSsrCheck.json")
    json.dump(s, open(path, "w", encoding="utf-8"), indent=2)
    return path

def shot(name, *flags):
    png = os.path.join(OUT, name + ".png")
    log = open(os.path.join(OUT, name + ".log"), "w", encoding="utf-8", errors="replace")
    subprocess.run([EXE, "--project=" + PROJ, "--scene=PuddleWaterSsrCheck.json", "--exit-after=20", "--frame-dt=0.0166667",
                    "--screenshot=" + png, CAM, "--cam-fov=60", "--rain-time=12", "--backend=d3d12", *EXTRA, *flags],
                   stdout=log, stderr=subprocess.STDOUT)
    return np.asarray(Image.open(png).convert("RGB")).astype(np.float64)

def project(p, x0, y0):
    f = TARGET - EYE; f /= np.linalg.norm(f)
    r = np.cross([0, 1, 0], f); r /= np.linalg.norm(r); u = np.cross(f, r)
    d = p - EYE; z = d @ f
    t = math.tan(FOV / 2)
    sx = (d @ r) / (z * t * VIEW_W / VIEW_H); sy = (d @ u) / (z * t)
    return x0 + (sx * 0.5 + 0.5) * VIEW_W, y0 + (0.5 - sy * 0.5) * VIEW_H

def floor_point(px, py, x0, y0):
    f = TARGET - EYE; f /= np.linalg.norm(f)
    r = np.cross([0, 1, 0], f); r /= np.linalg.norm(r); u = np.cross(f, r)
    t = math.tan(FOV / 2)
    sx = ((px - x0) / VIEW_W - 0.5) * 2; sy = (0.5 - (py - y0) / VIEW_H) * 2
    d = f + r * sx * t * VIEW_W / VIEW_H + u * sy * t
    k = -EYE[1] / d[1]
    return EYE + d * k, d / np.linalg.norm(d)

def lin(c):
    c = c / 255.0
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)

path = make_scene()
try:
    on = shot("ssr_on"); off = shot("ssr_off", "--ssr=0"); rain = shot("rain_v18", "--debug-view=18")
finally:
    os.remove(path)

# 씬 뷰 원점: 기둥 직접 상의 가로 중심(좌우 끝의 가운데)과 꼭대기 줄을 투영과 맞춰 찾음 (창 배치가 바뀌어도 되게)
lines = []
def measured_direct(img, x, z, c):
    target = np.clip(np.array(c) * EXPOSURE, 0, 1)
    m = np.abs(lin(img) - target).max(axis=2) < 0.06
    return m
best = None
masks = [measured_direct(on, x, z, c) for (x, z), c in PILLARS]
for x0 in range(220, 246):
    for y0 in range(60, 86):
        err = 0.0
        for ((x, z), c), m in zip(PILLARS, masks):
            tx, ty = project(np.array([x, 2.0, z + HALF]), x0, y0)
            mx_, my_ = project(np.array([x, 1.0, z]), x0, y0)
            row = m[int(round(my_))]
            xs = np.nonzero(row[int(mx_) - 25:int(mx_) + 25])[0]
            colm = m[:, int(round(mx_))]
            ys = np.nonzero(colm[int(ty) - 25:int(ty) + 25])[0]
            if len(xs) == 0 or len(ys) == 0: err += 50; continue
            err += abs((xs[0] + xs[-1]) / 2 + int(mx_) - 25 + 0.5 - mx_) + abs(ys[0] + int(ty) - 25 - ty)
        if best is None or err < best[0]: best = (err, x0, y0)
_, X0, Y0 = best
lines.append("씬 뷰 원점 (직접 상 꼭대기로 맞춤): %d, %d" % (X0, Y0))
lines.append("기둥  직접꼭대기(계산,측정)  반사끝(계산,측정)  차이px  | 반사 W·ao 측정  Schlick F  비")
for (x, z), c in PILLARS:
    target = np.clip(np.array(c) * EXPOSURE, 0, 1)
    tx, ty = project(np.array([x, 2.0, z + HALF]), X0, Y0)    # 위에서 보이는 윗변 = 뒤쪽 모서리
    bx, by = project(np.array([x, 0.0, z - HALF]), X0, Y0)
    mx, my = project(np.array([x, -2.0, z - HALF]), X0, Y0)   # 거울상에서 보이는 끝 = 앞쪽 모서리
    cx = int(round(bx))
    col_on = lin(on[:, cx]); col_off = lin(off[:, cx])
    m = np.abs(col_on - target).max(axis=1) < 0.08
    top = next((y for y in range(int(ty) - 30, int(by)) if m[y]), None)
    # 반사 끝: 기둥 폭(투영) 안쪽 열마다 켬 − 끔 이 기둥 색 채널에서 의미 있게 밝은 마지막 줄 (씬 뷰 안에서만), 열들의 중앙값
    ch = int(np.argmax(target))
    lx, _ = project(np.array([x - HALF, 0.0, z - HALF]), X0, Y0); rx, _ = project(np.array([x + HALF, 0.0, z - HALF]), X0, Y0)
    delta_all = lin(on) - lin(off)
    ends = []
    for c in range(int(math.ceil(lx)) + 1, int(math.floor(rx)) - 1 + 1):
        rows = [y for y in range(int(by) + 2, BOTTOM) if delta_all[y, c, ch] > 0.15 * target[ch] * 0.04]
        if rows and rows[-1] < BOTTOM - 1: ends.append(rows[-1] + 1)
    end = float(np.median(ends)) if ends else None
    delta = delta_all[:, cx]
    refl = [y for y in range(int(by) + 2, BOTTOM) if delta[y, ch] > 0.15 * target[ch] * 0.04]
    ratios = []
    for y in refl:
        if y < by + 4 or y > my - 4: continue
        if rain[y, cx, 2] < 250: continue   # 웅덩이 = 1 인 픽셀만 (디버그 뷰 18 의 B)
        p, d = floor_point(cx + 0.5, y + 0.5, X0, Y0)
        ndotv = max(-d[1], 0)
        F = 0.04 + 0.96 * (1 - ndotv) ** 5
        w = delta[y, ch] / target[ch]
        ratios.append((np.linalg.norm(p - EYE), w, F))
    if ratios:
        dist, w, F = np.median(np.array(ratios), axis=0)
    else:
        dist = w = F = float("nan")
    lines.append("(%.1f,%.1f)  %.1f,%s  %.1f,%s  %s  | 거리 %.1f m W·ao %.3f F %.3f 비 %.2f" % (
        x, z, ty, top, my, end, ("%.1f (열 %d개)" % (end - my, len(ends))) if end else "-", dist, w, F, w / F if F == F else float("nan")))
open(os.path.join(OUT, "ssr_check.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
print("\n".join(lines))
