# python shots.py <root> <out> <tag> <frames a-b> -- <args...>   : 프레임마다 따로 실행해 씬 뷰 스크린샷
import subprocess, sys, os, time
root, out, tag, fr = sys.argv[1:5]; args = sys.argv[6:]
EXE = os.path.join(root, os.environ.get("CFG", r"x64\Release") + r"\SherlockEditor.exe")
PROJ = os.path.join(root, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
out = os.path.abspath(out); os.makedirs(out, exist_ok=True)
a, b = map(int, fr.split("-"))
for f in range(a, b + 1):
    png = os.path.join(out, f"{tag}_{f}.png")
    cmd = [EXE, f"--project={PROJ}", f"--exit-after={f}", f"--screenshot={png}"] + args
    t = time.time()
    r = subprocess.run(cmd, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=900)
    fails = [l for l in r.stdout.splitlines() if "[실패]" in l or "[오류]" in l]
    print(f"{tag}_{f} rc={r.returncode} {time.time()-t:4.1f}s ok={os.path.exists(png)} fails={len(fails)}", flush=True)
