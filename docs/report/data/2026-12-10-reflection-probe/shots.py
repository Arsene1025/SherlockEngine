# 회귀 스크린샷: python shots.py <출력폴더> [backend ...]
import subprocess, sys, os, time
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.path.join(ROOT, r"x64\Debug\SherlockEditor.exe")
PROJ = os.path.join(ROOT, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
SCENES = [
    ("DamagedHelmet", "DamagedHelmet.json", []),
    ("Cubemap", "Cubemap.json", []),
    ("DeferredMaterials", "DeferredMaterials.json", ["--cluster-gpu=0"]),
    ("CharacterMaterials", "CharacterMaterials.json", []),
    ("Rain", "Rain.json", ["--rain-time=12", "--frame-dt=0.0166667"]),
    ("Ocean", "Ocean.json", []),
    ("PuddleMain", "PuddleWater.json", ["--cam-look=0,1.7,-4;0,0.6,8", "--rain-time=12", "--frame-dt=0.0166667"]),
    ("PuddleCeleste", "PuddleWater.json", ["--cam-look=4.5,1.4,2.5;4.5,0.3,5", "--rain-time=12", "--frame-dt=0.0166667"]),
]
out = os.path.abspath(sys.argv[1])
backends = sys.argv[2:] or ["d3d11", "d3d12"]
only = os.environ.get("ONLY")
os.makedirs(out, exist_ok=True)
for be in backends:
    for name, scene, extra in SCENES:
        if only and name not in only.split(","): continue
        png = os.path.join(out, f"{name}_{be}.png")
        args = [EXE, f"--project={PROJ}", f"--scene={scene}", "--exit-after=40", f"--screenshot={png}", f"--backend={be}"] + extra + sys.argv[0:0]
        args += os.environ.get("EXTRA", "").split() if os.environ.get("EXTRA") else []
        t = time.time()
        r = subprocess.run(args, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=600)
        fails = [l for l in r.stdout.splitlines() if "Live ID3D12" not in l and "Live Object" not in l and ("[실패]" in l or "D3D12:" in l or "D3D11 ERROR" in l)]
        print(f"{name:20s} {be} rc={r.returncode} {time.time()-t:5.1f}s exists={os.path.exists(png)} fails={len(fails)}")
        for l in fails[:5]: print("   ", l[:200])
