# python run1.py <png> [추가 플래그...] — PuddleWater 한 번 실행, 로그에서 프로브·오류 줄만
import subprocess, sys, os
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.path.join(ROOT, r"x64\Debug\SherlockEditor.exe")
PROJ = os.path.join(ROOT, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
png = os.path.abspath(sys.argv[1])
os.makedirs(os.path.dirname(png), exist_ok=True)
extra = sys.argv[2:]
if not any(a.startswith("--cam-look") for a in extra): extra.append("--cam-look=0,1.7,-4;0,0.6,8")
if not any(a.startswith("--backend") for a in extra): extra.append("--backend=d3d11")
args = [EXE, f"--project={PROJ}", "--scene=PuddleWater.json", "--rain-time=12", "--frame-dt=0.0166667", "--exit-after=40", f"--screenshot={png}"] + extra
r = subprocess.run(args, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=600)
for l in r.stdout.splitlines():
    if "Live ID3D12" in l or "Live Object" in l: continue
    if any(k in l for k in ("프로브", "[실패]", "[경고]", "D3D12:", "D3D11 ERROR", "D3D11 WARNING", "CORRUPTION", "EXECUTION ERROR", "GPU-BASED")): print(l[:220])
print("rc", r.returncode, "exists", os.path.exists(png))
