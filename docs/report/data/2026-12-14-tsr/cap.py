# python cap.py <tag> <scene> <a-b> [args...]   한 실행에서 a~b 프레임 연속 캡처 (--screenshot-frames)
# 환경: ROOT (엔진 루트, 기본 SherlockEngine-tsr), CFG (x64\Release), OUT (shots 폴더)
import subprocess, sys, os, time
S = os.path.dirname(os.path.abspath(__file__))
ROOT = os.environ.get("ROOT", r"C:\Users\User\Desktop\SherlockEngine-tsr")
EXE = os.path.join(ROOT, os.environ.get("CFG", r"x64\Release"), "SherlockEditor.exe")
PROJ = os.path.join(ROOT, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
OUT = os.environ.get("OUT", os.path.join(S, "shots"))
tag, scene, fr = sys.argv[1:4]; extra = sys.argv[4:]
a, b = map(int, fr.split("-"))
os.makedirs(OUT, exist_ok=True)
png = os.path.join(OUT, f"{tag}.png")
cmd = [EXE, f"--project={PROJ}", f"--scene={scene}", "--fixed-dt=0.0166667", "--particle-step=0.0166667", f"--exit-after={b + 1}",
       f"--screenshot={png}", f"--screenshot-frames={a}-{b}"] + extra
t = time.time()
r = subprocess.run(cmd, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=1800)
log = r.stdout + r.stderr
open(os.path.join(OUT, f"{tag}.log"), "w", encoding="utf-8").write(log)
n = sum(os.path.exists(os.path.join(OUT, f"{tag}_{f}.png")) for f in range(a, b + 1))
bad = [l for l in log.splitlines() if "[오류]" in l or "[실패]" in l or "D3D12 ERROR" in l or "CORRUPTION" in l]
print(f"{tag} rc={r.returncode} {time.time() - t:5.1f}s shots={n}/{b - a + 1} errors={len(bad)}", flush=True)
for l in bad[:5]:
    print("  ", l)
