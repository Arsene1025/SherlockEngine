# 반사 프로브 화면 검사 (docs/features/puddle-water/reflection-probe-record.html 검증 절). 스크린샷 폴더는 shots.py·run1.py 로 만듦.
#   python checks.py <base 폴더> <after 폴더>
#   base:  base/PuddleMain_d3d11.png, base/PuddleCeleste_d3d11.png (프로브 추가 전 바이너리), base_dbg24/PuddleMain_d3d11.png·PuddleCeleste_d3d11.png (--debug-view=24)
#   after: main_on_d3d11.png, celeste_on_d3d11.png, main_on_nossr_d3d11.png (--ssr=0), main_dbg26_d3d11.png (--debug-view=26)
# 장면 뷰 영역 = 1280×720 스크린샷의 (270, 72)–(663, 342).
#   1) SSR 실패 경계: 디버그 뷰 24 의 녹색 (대상인데 못 맞음) 중 노랑 (맞음) 에서 3 px 안의 픽셀과, 노랑 중 녹색에서 3 px 안의 픽셀의 평균 휘도 차 (sRGB 8 비트 / 255)
#   2) 박스 투영 위치: 간판 (주황) 반사의 범위를 SSR 켬과 --ssr=0 (프로브만) 에서 비교
#   3) 하늘 몫: 디버그 뷰 26 에서 무게 1·덮임 0 인 바닥 픽셀이 프로브 전과 얼마나 다른지, 덮임 경계에서 떨어진 거리별
import sys, os
import numpy as np
from PIL import Image
BOX = (270, 72, 663, 342)
base, after = sys.argv[1], sys.argv[2]
def load(p): return np.asarray(Image.open(p).convert('RGB').crop(BOX)).astype(np.int32)
def dilate(m, r):
    out = m.copy()
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1): out |= np.roll(np.roll(m, dy, 0), dx, 1)
    return out
lum = np.array([0.2126, 0.7152, 0.0722])
print('1) SSR 실패 경계의 밝기 차 (녹색 쪽 − 노랑 쪽, 0..1)')
for view, b, a, dbg in (('main', 'base/PuddleMain_d3d11.png', 'main_on_d3d11.png', 'base_dbg24/PuddleMain_d3d11.png'),
                        ('celeste', 'base/PuddleCeleste_d3d11.png', 'celeste_on_d3d11.png', 'base_dbg24/PuddleCeleste_d3d11.png')):
    d = load(os.path.join(base, dbg)) / 255
    green = (d[..., 1] > 0.5) & (d[..., 0] < 0.1); yellow = (d[..., 1] > 0.5) & (d[..., 0] > 0.5)
    gb = green & dilate(yellow, 3); yb = yellow & dilate(green, 3)
    for name, p in (('before', os.path.join(base, b)), ('after', os.path.join(after, a))):
        L = (load(p) / 255) @ lum
        print(f'  {view:7s} {name:6s} green-edge {gb.sum():5d} px {L[gb].mean():.3f}  yellow-edge {yb.sum():5d} px {L[yb].mean():.3f}  step {L[gb].mean() - L[yb].mean():+.3f}')
print('2) 간판 반사 범위 (장면 뷰 좌표, x 150..300, y 130 아래)')
for name in ('main_on_d3d11.png', 'main_on_nossr_d3d11.png'):
    im = load(os.path.join(after, name)); R, G, B = im[..., 0], im[..., 1], im[..., 2]
    m = (R > 170) & (R - B > 60) & (G > 120) & (G < 215); m[:130, :] = False; m[:, :150] = False; m[:, 300:] = False
    ys, xs = np.nonzero(m)
    print(f'  {name:26s} {m.sum():4d} px  x {xs.min()}..{xs.max()}  y {ys.min()}..{ys.max()}')
print('2b) 간판 반사 띠 (열·행마다 주황 5 px 이상인 범위 — 흩어진 주황 빗방울 점을 뺌)')
for name in ('main_on_d3d11.png', 'main_on_nossr_d3d11.png'):
    im = load(os.path.join(after, name)); R, G, B = im[..., 0], im[..., 1], im[..., 2]
    m = (R > 180) & (R - B > 50) & (G > 120); m[:130, :] = False; m[:, :150] = False; m[:, 300:] = False
    xs = np.nonzero(m.sum(0) >= 5)[0]; ys = np.nonzero(m.sum(1) >= 5)[0]
    print(f'  {name:26s} 띠 x {xs.min()}..{xs.max()}  y {ys.min()}..{ys.max()}')
print('3) 하늘 몫 바닥 픽셀의 변화 (프로브 전 대비, 8 비트)')
d26 = load(os.path.join(after, 'main_dbg26_d3d11.png'))
sky = (d26[..., 0] > 200) & (d26[..., 1] < 30); sky[:130, :] = False
covered = d26[..., 1] >= 30
diff = np.abs(load(os.path.join(after, 'main_on_d3d11.png')) - load(os.path.join(base, 'base/PuddleMain_d3d11.png'))).max(2)
for r in (0, 2, 5, 10, 20):
    far = sky & ~dilate(covered, r) if r else sky
    print(f'  덮임 경계에서 {r:2d} px 밖: {far.sum():5d} px, 바뀐 것 (>1) {(diff[far] > 1).sum():5d}, 최대 {diff[far].max() if far.sum() else 0}')
