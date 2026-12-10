# 파티클 스크린샷 (docs/features/vfx-gpu-particles/particle-idle-skip-plan.html 3.2): python shots.py <출력폴더> [backend ...]
#   환경 변수 EXTRA="--particle-idle-skip=0" 처럼 플래그를 더함, ONLY="ParticleAll,..." 로 고름.
#   STEP=0.0001 은 고정 스텝을 바꿈, FRAMES=30,53,60 은 프레임 목록을 덮어씀 (모든 이미터가 쉬는 구간 확인용).
#   고정 스텝 --particle-step=0.016, 편집 모드. 프레임 수는 SCENES 의 frames.
import subprocess, sys, os, time
sys.stdout.reconfigure(encoding="utf-8")
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.environ.get("EXE", os.path.join(ROOT, r"x64\Debug\SherlockEditor.exe"))
PROJ = os.path.join(ROOT, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
SCENES = [
    ("ParticleAll", "ParticleAll.json", [], [40, 120]),
    ("ParticleAlphaSort", "ParticleAlphaSort.json", [], [40, 120]),
    ("ParticleSpawn", "ParticleSpawn.json", [], [40, 120]),
    ("ParticleOrtho", "ParticleOrtho.json", [], [40, 120]),
    # 테스트 맵: 깜빡이는 이미터는 65 에 깨어나 89 까지 보이고 90~94 는 빈 채로 돌다가 95 부터 쉼, 128 에 다시 깨어남 (sweep.py)
    ("ParticleIdleSkip", "ParticleIdleSkip.json", [], [64, 65, 89, 90, 100, 128, 140, 152]),
]
out = os.path.abspath(sys.argv[1])
backends = sys.argv[2:] or ["d3d11", "d3d12"]
only = os.environ.get("ONLY")
extra_env = os.environ.get("EXTRA", "").split()
os.makedirs(out, exist_ok=True)
for be in backends:
    for name, scene, extra, frames in SCENES:
        if only and name not in only.split(","): continue
        for n in ([int(x) for x in os.environ["FRAMES"].split(",")] if os.environ.get("FRAMES") else frames):
            png = os.path.join(out, f"{name}_f{n}_{be}.png")
            args = [EXE, f"--project={PROJ}", f"--scene={scene}", f"--exit-after={n}", f"--screenshot={png}", f"--backend={be}", "--particle-step=" + os.environ.get("STEP", "0.016")] + extra + extra_env
            t = time.time()
            r = subprocess.run(args, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=600)
            fails = [l for l in r.stdout.splitlines() if "Live ID3D12" not in l and "Live Object" not in l and ("[실패]" in l or "D3D12:" in l or "D3D11 ERROR" in l)]
            part = [l.split("자동 검증: ")[-1] for l in r.stdout.splitlines() if "자동 검증: 파티클" in l]
            print(f"{name:18s} f{n:<4d} {be} rc={r.returncode} {time.time()-t:5.1f}s exists={os.path.exists(png)} fails={len(fails)} {part[-1] if part else ''}")
            for l in fails[:5]: print("   ", l[:200])
