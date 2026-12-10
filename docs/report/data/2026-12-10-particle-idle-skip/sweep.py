# 프레임별 파티클 통계: python sweep.py <첫 프레임> <끝 프레임> [backend] — ParticleIdleSkip.json, 고정 스텝 0.016, 건너뛰기 켬.
# 프레임마다 실행 한 번 (--exit-after=N 의 마지막 프레임 통계). 깜빡이는 이미터가 깨어나는 · 쉬는 프레임을 찾는 데 씀.
import subprocess, sys, os
sys.stdout.reconfigure(encoding="utf-8")
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.environ.get("EXE", os.path.join(ROOT, r"x64\Debug\SherlockEditor.exe"))
PROJ = os.path.join(ROOT, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
a, b = int(sys.argv[1]), int(sys.argv[2])
be = sys.argv[3] if len(sys.argv) > 3 else "d3d11"
for n in range(a, b + 1):
    r = subprocess.run([EXE, f"--project={PROJ}", "--scene=ParticleIdleSkip.json", f"--exit-after={n}", f"--backend={be}", "--particle-step=" + os.environ.get("STEP", "0.016")] + os.environ.get("EXTRA", "").split(),
                       cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=300)
    part = [l.split("자동 검증: 파티클 ")[-1] for l in r.stdout.splitlines() if "자동 검증: 파티클" in l]
    print(n, part[-1] if part else "(no line)", flush=True)
