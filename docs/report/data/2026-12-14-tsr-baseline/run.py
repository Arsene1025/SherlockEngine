# python run.py <tag> <scene> <a-b> <args...>
import subprocess, sys, os, time
S = os.path.dirname(os.path.abspath(__file__))
EXE = r"C:\Users\User\Desktop\Nereides-Engine\x64\Release\SherlockEditor.exe"
PROJ = r"C:\Users\User\Desktop\Nereides-Engine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock"
tag, scene, fr = sys.argv[1:4]; extra = sys.argv[4:]
a, b = map(int, fr.split("-"))
out = os.path.join(S, "shots"); os.makedirs(out, exist_ok=True)
for f in range(a, b + 1):
    png = os.path.join(out, f"{tag}_{f}.png")
    if os.path.exists(png): continue
    cmd = [EXE, f"--project={PROJ}", f"--scene={os.path.join(S, scene)}", "--play=1", "--particle-step=0.0166667", "--gizmos=0", "--maximize-on-play=1", f"--exit-after={f}", f"--screenshot={png}"] + extra
    t = time.time()
    r = subprocess.run(cmd, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=900)
    print(f"{tag}_{f} rc={r.returncode} {time.time()-t:4.1f}s ok={os.path.exists(png)}", flush=True)
