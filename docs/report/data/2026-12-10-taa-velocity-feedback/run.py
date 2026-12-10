# TAA 속도 비중 측정: python run.py <출력폴더> <모드: still|motion|repeat|base> [backend]
#   still : 정지 카메라, 프레임 150~158 (Halton 8위상 한 바퀴 + 1) 을 따로 실행해 찍음. 설정 = off / fixed / adaptive × ssr 0·1
#   motion: 카메라 옆 이동 (느림·빠름), 60 프레임째 한 장. 설정 = off / fixed / adaptive
#   repeat: fixed·ssr0 의 150 프레임을 한 번 더 (같은 바이너리 잡음 바닥)
#   base  : fixed·ssr0·150 과 adaptive 끔 플래그 없이 같은 인자 (옛 바이너리와 비트 대조용)
import subprocess, sys, os, time
ROOT = r"C:\Users\User\Desktop\SherlockEngine"
EXE = os.path.join(ROOT, r"x64\Debug\SherlockEditor.exe")
PROJ = os.path.join(ROOT, r"Projects\SherlockTestScenes\SherlockTestScenes.sherlock")
COMMON = ["--scene=PuddleWater.json", "--rain-time=12", "--frame-dt=0.0166667"]
LOOK = "--cam-look=0,1.7,-4;0,0.6,8"
CONFIGS = {
    "off": ["--taa=0"],
    "fixed": ["--taa=1", "--taa-velocity-feedback=0"],
    "adaptive": ["--taa=1", "--taa-velocity-feedback=1"],
}
out = os.path.abspath(sys.argv[1]); mode = sys.argv[2]; be = sys.argv[3] if len(sys.argv) > 3 else "d3d11"
extra = os.environ.get("EXTRA", "").split()
os.makedirs(out, exist_ok=True)

def shot(name, frame, args):
    png = os.path.join(out, name + ".png")
    cmd = [EXE, f"--project={PROJ}", f"--exit-after={frame}", f"--screenshot={png}", f"--backend={be}"] + COMMON + args + extra
    t = time.time()
    r = subprocess.run(cmd, cwd=os.path.dirname(EXE), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=600)
    fails = [l for l in r.stdout.splitlines() if "Live " not in l and ("[실패]" in l or "D3D12:" in l or "D3D11 ERROR" in l or "[오류]" in l)]
    print(f"{name:34s} rc={r.returncode} {time.time()-t:5.1f}s ok={os.path.exists(png)} fails={len(fails)}", flush=True)
    for l in fails[:3]: print("   ", l[:200])

if mode == "still":
    for ssr in (0, 1):
        for cfg, cargs in CONFIGS.items():
            for f in range(150, 159):
                shot(f"still_{cfg}_ssr{ssr}_{f}", f, cargs + [LOOK, f"--ssr={ssr}"])
elif mode == "repeat":
    shot("still_fixed_ssr0_150_rep", 150, CONFIGS["fixed"] + [LOOK, "--ssr=0"])
elif mode == "base":
    shot("base_fixed_ssr0_150", 150, ["--taa=1", LOOK, "--ssr=0"] + (["--taa-velocity-feedback=0"] if os.environ.get("NEW") else []))
elif mode == "ref":
    # 이동 끝 자리 찾기: TAA 끔 정지 화면을 걸음 수 후보마다 찍어 motion_*_off 와 같은 것을 고름. 그 자리의 정지 TAA 150 프레임 = 기준
    for label, dx in (("slow", 0.011), ("fast", 0.146)):
        x0 = -dx * 29.0
        for n in (57, 58, 59):
            x = x0 + dx * n
            look = f"--cam-look={x:.4f},1.7,-4;{x:.4f},0.6,8"
            shot(f"pose_{label}_{n}_off", 60, CONFIGS["off"] + [look, "--ssr=0"])
            shot(f"pose_{label}_{n}_ref", 150, CONFIGS["adaptive"] + [look, "--ssr=0"])
elif mode == "tune":
    # 기준 속도만 바꿔 느림·빠름 이동 (정지 픽셀은 기준 속도와 무관)
    for label, dx in (("slow", 0.011), ("fast", 0.146)):
        x0 = -dx * 29.0
        look = f"--cam-look={x0:.4f},1.7,-4;{x0:.4f},0.6,8"
        for sp in os.environ.get("SPEEDS", "1 2").split():
            shot(f"motion_{label}_adaptive_sp{sp}", 60, CONFIGS["adaptive"] + [f"--taa-feedback-speed={sp}", look, f"--cam-move={dx},0,0", "--ssr=0"])
elif mode == "motion":
    # f = 328 px (뷰 높이 272, fovY 45°), 12 m 앞 물체 기준 픽셀 속도. 60 프레임 중 58 걸음 움직임, 끝 프레임이 가운데 근처
    for label, dx in (("slow", 0.011), ("fast", 0.146)):
        x0 = -dx * 29.0
        look = f"--cam-look={x0:.4f},1.7,-4;{x0:.4f},0.6,8"
        for cfg, cargs in CONFIGS.items():
            shot(f"motion_{label}_{cfg}", 60, cargs + [look, f"--cam-move={dx},0,0", "--ssr=0"])
