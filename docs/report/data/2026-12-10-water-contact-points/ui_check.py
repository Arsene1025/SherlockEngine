# 에디터 쪽 검증 (계획 4장 저장·되돌리기, 2단계 인스펙터·씬 뷰 표시). usage: python ui_check.py <out dir>
# 인스펙터는 재질 칸이 길어 --inspector-scroll=max 로 맨 아래 (컴포넌트) 를 보이게 함.
#   ui_celeste   편집 모드, Celeste 선택 → 인스펙터의 points 두 줄 (foot_l·foot_r), 씬 뷰의 노랑 십자 + 원 둘 (기본 자세)
#   ui_missing   임시 사본 (Celeste points foot_l·toe_l·foot_r) 에서 Celeste 선택 → 가운데 줄에 빨간 missing, 씬 뷰 점은 둘
#   ui_chief     MasterChief 선택 → points 없음 (footNames 경로) 이어도 발 점 표시
#   ui_play      재생 90 프레임, Celeste 선택 → 걷는 발을 따라가는 점
#   roundtrip    불러온 맵을 프레임 12 에 저장 → 저장본의 points·contactHeight 가 원본과 같은가
#   undo         Celeste 선택 → 프레임 13 에 WaterInteractor 끄기 → 프레임 14 에 되돌리기 → 프레임 18 에 저장 → enabled 가 true 로, points 그대로
import json, os, subprocess, sys
sys.stdout.reconfigure(encoding="utf-8")
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.environ.get("EXE", ROOT + r"\x64\Debug\SherlockEditor.exe")
PROJ = ROOT + r"\Projects\SherlockTestScenes\SherlockTestScenes.sherlock"
SCENES = ROOT + r"\Projects\SherlockTestScenes\Assets\Scenes"
OUT = os.path.abspath(sys.argv[1]); os.makedirs(OUT, exist_ok=True)
FRONT = "--cam-look=4.5,1.0,1.6;4.5,0.3,5"

def run(name, scene, frames, *flags):
    log = os.path.join(OUT, name + ".log")
    with open(log, "w", encoding="utf-8") as f:
        subprocess.run([EXE, "--project=" + PROJ, "--scene=" + scene, "--exit-after=%d" % frames, "--frame-dt=0.0166667", "--rain-time=12",
                        "--screenshot=" + os.path.join(OUT, name + ".png")] + list(flags), stdout=f, stderr=subprocess.STDOUT)
    text = open(log, encoding="utf-8", errors="replace").read()
    print("%-11s errors %d" % (name, text.count("[실패]")))
    return text

def celeste_wi(scene):
    o = next(o for o in scene["objects"] if o["name"] == "Celeste")
    return next(c for c in o["components"] if c["type"] == "WaterInteractor")

source = json.load(open(os.path.join(SCENES, "PuddleWater.json"), encoding="utf-8-sig"))
run("ui_celeste", "PuddleWater.json", 20, "--select=Celeste", "--inspector-scroll=max", FRONT)
run("ui_chief", "PuddleWater.json", 20, "--select=MasterChief_v5.5_walk 1", "--inspector-scroll=max", "--cam-look=1.5,1.0,0.6;1.5,0.3,3")
run("ui_play", "PuddleWater.json", 90, "--select=Celeste", "--play=1", "--inspector-scroll=max", FRONT)

missing = json.loads(json.dumps(source))
celeste_wi(missing)["points"].insert(1, {"joint": "toe_l", "offset": [0, 0, 0], "radius": 0.0})
path = os.path.join(SCENES, "PuddleWaterMissing.json")
json.dump(missing, open(path, "w", encoding="utf-8"), indent=1)
try:
    run("ui_missing", "PuddleWaterMissing.json", 20, "--select=Celeste", "--inspector-scroll=max", FRONT)
finally:
    os.remove(path)

rt = os.path.join(OUT, "roundtrip.json")
run("roundtrip", "PuddleWater.json", 20, "--save=" + rt)
saved = json.load(open(rt, encoding="utf-8-sig"))
a, b = celeste_wi(source), celeste_wi(saved)
print("roundtrip: points equal %s, contactHeight %s -> %s" % (a["points"] == b["points"], a["contactHeight"], b["contactHeight"]))
print("  saved points:", json.dumps(b["points"]))

un = os.path.join(OUT, "undo.json")
text = run("undo", "PuddleWater.json", 24, "--select=Celeste", "--toggle-component=WaterInteractor", "--undo=1", "--save-after=" + un)
for line in text.splitlines():
    if "toggle-component" in line or "WaterInteractor enabled" in line or "되돌리기" in line:
        print("  log:", line.strip()[:160])
after = celeste_wi(json.load(open(un, encoding="utf-8-sig")))
print("undo: enabled %s, points equal %s" % (after["enabled"], after["points"] == a["points"]))
