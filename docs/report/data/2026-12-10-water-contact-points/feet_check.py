# 접촉점 검증 (계획 4장): PuddleWater.json 의 임시 사본 다섯 개로 재생하고, RendererRainWaves.cpp 에 잠깐 넣은 WCPLOG 줄(발마다
# 프레임·슬롯·위치·높이·접촉·디딤·속력)을 모아 비교함. 사본은 만들었다가 지움.
#   map     맵 그대로: Celeste points foot_l·foot_r + contactHeight 0.10, MasterChief footNames "toebase" + 0.08 (높이·디딤 표)
#   names   Celeste footNames "ball" (points 없음), contactHeight 0.08. MasterChief 그대로 (footNames "toebase")
#   points  Celeste points ball_l·ball_r + 0.08, MasterChief points mixamorig:LeftToeBase·mixamorig:RightToeBase
#   offset  points 와 같고 오프셋만: Celeste ball_l (0.05,0,0)·ball_r (0,0.05,0), MasterChief LeftToeBase (0,0,0.05)·RightToeBase (0.05,0,0)
#   missing Celeste points ball_l·toe_l(없는 조인트)·ball_r + 0.08
# 출력의 dp = 오프셋 점과 오프셋 없는 점 사이 거리.
# usage: python feet_check.py <out dir> [frames]
import json, os, re, subprocess, sys
sys.stdout.reconfigure(encoding="utf-8")
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.environ.get("EXE", ROOT + r"\x64\Debug\SherlockEditor.exe")
PROJ = ROOT + r"\Projects\SherlockTestScenes\SherlockTestScenes.sherlock"
SCENES = ROOT + r"\Projects\SherlockTestScenes\Assets\Scenes"
OUT = os.path.abspath(sys.argv[1]); FRAMES = int(sys.argv[2]) if len(sys.argv) > 2 else 240
os.makedirs(OUT, exist_ok=True)
CHIEF, CELESTE = "MasterChief_v5.5_walk 1", "Celeste"

def pt(joint, offset=(0.0, 0.0, 0.0)):
    return {"joint": joint, "offset": list(offset), "radius": 0.0}

def variant(name):
    scene = json.load(open(os.path.join(SCENES, "PuddleWater.json"), encoding="utf-8-sig"))
    def wi(obj_name):
        o = next(o for o in scene["objects"] if o["name"] == obj_name)
        return next(c for c in o["components"] if c["type"] == "WaterInteractor")
    c, m = wi(CELESTE), wi(CHIEF)
    if name != "map":
        c["contactHeight"] = 0.08
    if name == "names":
        c["points"] = []; c["footNames"] = "ball"
    elif name == "points":
        c["points"] = [pt("ball_l"), pt("ball_r")]
        m["points"] = [pt("mixamorig:LeftToeBase"), pt("mixamorig:RightToeBase")]
    elif name == "offset":
        c["points"] = [pt("ball_l", (0.05, 0, 0)), pt("ball_r", (0, 0.05, 0))]
        m["points"] = [pt("mixamorig:LeftToeBase", (0, 0, 0.05)), pt("mixamorig:RightToeBase", (0.05, 0, 0))]
    elif name == "missing":
        c["points"] = [pt("ball_l"), pt("toe_l"), pt("ball_r")]
    ids = {o["name"]: o["id"] for o in scene["objects"]}
    return scene, ids

def run(name):
    scene, ids = variant(name)
    file = "PuddleWaterContact_%s.json" % name
    path = os.path.join(SCENES, file)
    with open(path, "w", encoding="utf-8", newline="\r\n") as f:
        json.dump(scene, f, indent=2, ensure_ascii=False)
    try:
        log = os.path.join(OUT, name + ".log")
        with open(log, "w", encoding="utf-8") as f:
            subprocess.run([EXE, "--project=" + PROJ, "--scene=" + file, "--exit-after=%d" % FRAMES, "--frame-dt=0.0166667", "--rain-time=12",
                            "--play=1", "--cam-look=3,3.5,-1;3,0,4.5", "--screenshot=" + os.path.join(OUT, name + ".png")], stdout=f, stderr=subprocess.STDOUT)
    finally:
        os.remove(path)
    rows = {}
    for line in open(log, encoding="utf-8", errors="replace"):
        m = re.search(r"WCPLOG f=(\d+) obj=(\d+) slot=(\d+) p=([-\d.]+),([-\d.]+),([-\d.]+) h=([-\d.]+) c=(\d) land=(\d) v=([-\d.]+) r=([\d.]+)", line)
        if m:
            f, obj, slot = int(m[1]), int(m[2]), int(m[3])
            rows[(f, obj, slot)] = tuple(float(x) for x in m.groups()[3:])
    waves = re.findall(r"waves=\S+ waveSteps=\S+ waveFeet=(\d+) waveStepTotal=(\d+)", open(log, encoding="utf-8", errors="replace").read())
    return rows, ids, waves[-1] if waves else None

results = {n: run(n) for n in ("map", "names", "points", "offset", "missing")}
ids = results["points"][1]
ce, ch = ids[CELESTE], ids[CHIEF]
print("frames", FRAMES, "Celeste id", ce, "MasterChief id", ch)
for n, (rows, _, w) in results.items():
    print("%-8s rows=%d  slots(Celeste)=%s slots(MasterChief)=%s  last waveFeet/stepTotal=%s" % (n, len(rows),
          sorted({k[2] for k in rows if k[1] == ce}), sorted({k[2] for k in rows if k[1] == ch}), w))

# 1) names vs points: 같은 프레임·슬롯의 위치·높이·접촉·디딤·속력이 비트로 같은가
a, b = results["names"][0], results["points"][0]
same = sum(1 for k in a if k in b and a[k] == b[k])
print("names vs points: keys %d / %d, identical rows %d" % (len(a), len(b), same))

# 2) offset: 오프셋 위치와 points 위치의 거리 (기대 0.05 m)
o = results["offset"][0]
for obj, label in ((ce, "Celeste"), (ch, "MasterChief")):
    for slot in (0, 1):
        d = [sum((o[k][i] - b[k][i]) ** 2 for i in range(3)) ** 0.5 for k in b if k[1] == obj and k[2] == slot and k in o]
        print("offset %-11s slot %d: |dp| min %.6f max %.6f m (n=%d)" % (label, slot, min(d), max(d), len(d)))

# 3) missing: 슬롯 0·2 만 있고, 슬롯 2 = points 의 슬롯 1 (ball_r) 과 같은가 (발 기억이 밀리지 않음)
mi = results["missing"][0]
s2 = [k for k in mi if k[1] == ce and k[2] == 2]
eq = sum(1 for k in s2 if mi[k] == b.get((k[0], ce, 1)))
eq0 = sum(1 for k in mi if k[1] == ce and k[2] == 0 and mi[k] == b.get(k))
print("missing: Celeste slots %s, slot2 == points slot1: %d / %d, slot0 == points slot0: %d" % (sorted({k[2] for k in mi if k[1] == ce}), eq, len(s2), eq0))

# 4) 발 높이·접촉: 슬롯마다 높이 범위, 접촉 프레임, 디딤 횟수와 프레임, 접촉 중 속력 중앙값, 접촉 중 최대 높이
for variant_name in ("points", "map"):
  b = results[variant_name][0]
  print("[%s]" % variant_name)
  for obj, label in ((ce, "Celeste"), (ch, "MasterChief")):
    for slot in (0, 1):
        ks = sorted(k for k in b if k[1] == obj and k[2] == slot)
        hs = [b[k][3] for k in ks]; cs = [b[k][4] for k in ks]; lands = sum(int(b[k][5]) for k in ks)
        vs = sorted(b[k][6] for k in ks if b[k][4] == 1 and b[k][6] > 0)
        print("  %-11s slot %d: h min %.3f max %.3f, contact frames %d / %d, landings %d at %s, contact speed median %.2f m/s, h(contact) max %.3f" % (
            label, slot, min(hs), max(hs), int(sum(cs)), len(ks), lands, [k[0] for k in ks if b[k][5] == 1], vs[len(vs) // 2] if vs else 0, max(h for h, c in zip(hs, cs) if c == 1)))
# 프레임별 높이 표 (Celeste: 발볼 = points 변형, 발목 = 맵) → csv
b, mp = results["points"][0], results["map"][0]
with open(os.path.join(OUT, "celeste_heights.csv"), "w") as f:
    f.write("frame,ball_l,c_ball_l,ball_r,c_ball_r,foot_l,c_foot_l,foot_r,c_foot_r\n")
    for fr in sorted({k[0] for k in b}):
        v = [b.get((fr, ce, 0)), b.get((fr, ce, 1)), mp.get((fr, ce, 0)), mp.get((fr, ce, 1))]
        if all(v): f.write("%d," % fr + ",".join("%.4f,%d" % (x[3], x[4]) for x in v) + "\n")
