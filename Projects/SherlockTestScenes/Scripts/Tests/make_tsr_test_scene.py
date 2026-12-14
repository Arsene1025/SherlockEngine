# TSR식 시간 업스케일러 테스트 맵 생성 (docs/features/tsr/tsr-plan.html 0단계). 기존 씬은 고치지 않음.
#
#   Tsr.json  맵 하나. 카메라 (0, 1.6, 0) 에서 +Z 를 봄 (시점은 --cam-look, 화각은 --cam-fov=40).
#     씬 뷰 높이 약 443 px · 세로 화각 40° 이면 거리 z 에서 1 px = z × 0.00164 m.
#     어두운 벽: z = 14 m, 폭 16 m · 높이 6 m. 위로 하늘이 조금 보임.
#     가로 발광 띠: 벽 앞 (z = 13.94), 폭 4 m, 높이 0.008 · 0.012 · 0.018 · 0.025 · 0.04 m (약 0.35 · 0.52 · 0.78 · 1.09 · 1.74 px). 흰색·청록 두 줄.
#     세로 발광 띠: 같은 굵기, 길이 1.6 m, 벽 오른쪽.
#     가는 기둥: z = 7 m, 폭 0.006 · 0.01 · 0.015 m (약 0.5 · 0.87 · 1.3 px), 밝은 회색, 왼쪽.
#     난간: z = 5 m, 굵기 0.008 m 가로 막대 셋, 오른쪽 앞.
#     촘촘한 살: z = 10 m, 폭 0.02 m 세로 살 12 개 (간격 0.05 m), 오른쪽.
#     금속 구: z = 9 m 반지름 0.35 (하이라이트 한 점).
#     후처리: TAA 켬 (나머지 값은 씬 기본), 블룸·블러 끔. 하늘 = builtin:sky.
#
# 검증 실행 예 (편집 모드, 한 실행에서 연속 캡처):
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=Tsr.json --cam-look=0,1.6,0;0,1.6,10 --cam-fov=40
#                      --gizmos=0 --fixed-dt=0.0166667 --exit-after=170 --screenshot=<png> --screenshot-frames=150-166
# 실행: python make_tsr_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀)
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SCENES = os.path.normpath(os.path.join(HERE, "..", "..", "Assets", "Scenes"))
EYE = (0.0, 1.6, 0.0)


def load(name):
    with open(os.path.join(SCENES, name), encoding="utf-8-sig") as f:
        return json.load(f)


def save(name, scene):
    text = json.dumps(scene, indent=2, ensure_ascii=False)
    with open(os.path.join(SCENES, name), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(text + "\n")
    print("wrote", name)


def look(position, target):
    # 엔진 카메라 관례: forward = (cos(pitch) sin(yaw), −sin(pitch), cos(pitch) cos(yaw)), pitch 양수 = 아래
    dx, dy, dz = (t - p for t, p in zip(target, position))
    return math.atan2(dx, dz), -math.atan2(dy, math.hypot(dx, dz))


def main():
    base = load("CharacterMaterials.json")
    scene = {k: base[k] for k in ("version", "ambientColor", "clearColor")}
    materials = [dict(base["materials"][0])]   # 0 = 바닥 재질
    meshes = [base["meshes"][0], base["meshes"][1], base["meshes"][2]]   # 0 판 24 m, 1 구 (반지름 0.7), 2 상자 (한 변 1)

    def material(name, color, emissive=(0.0, 0.0, 0.0), roughness=0.6, metallic=0.0):
        materials.append(dict(materials[0], name=name, baseColor=list(color) + [1.0], emissive=list(emissive), roughness=roughness, metallic=metallic))
        return len(materials) - 1

    wall = material("Tsr/Wall", (0.02, 0.022, 0.025), roughness=0.8)
    glow_white = material("Tsr/GlowWhite", (1.0, 1.0, 1.0), emissive=(1.5, 1.5, 1.5))
    glow_cyan = material("Tsr/GlowCyan", (0.2, 0.8, 1.0), emissive=(0.3, 1.0, 1.5))
    pole = material("Tsr/Pole", (0.85, 0.85, 0.82), roughness=0.5)
    rail = material("Tsr/Rail", (0.75, 0.7, 0.6), roughness=0.4)
    slat = material("Tsr/Slat", (0.8, 0.45, 0.25), roughness=0.6)
    metal = material("Tsr/Metal", (0.95, 0.93, 0.9), roughness=0.08, metallic=1.0)
    scene["materials"] = materials
    scene["meshes"] = meshes

    floor = next(o for o in base["objects"] if o["name"] == "Floor")
    objects = [dict(floor, id=1, material=0, mesh=0, position=[0.0, 0.0, 8.0], scale=[1.0, 1.0, 1.0])]

    def add(name, mesh, mat, position, scale):
        objects.append({"id": len(objects) + 1, "material": mat, "mesh": mesh, "name": name, "position": list(position),
                        "rotation": [0.0, 0.0, 0.0], "scale": list(scale)})

    add("Wall14m", 2, wall, (0.0, 3.0, 14.1), (16.0, 6.0, 0.2))
    sizes = [0.008, 0.012, 0.018, 0.025, 0.04]
    for i, h in enumerate(sizes):
        y = 2.9 - 0.45 * i
        add("LineH_W_%g" % h, 2, glow_white, (-3.2, y, 13.97), (4.0, h, 0.02))
        add("LineH_C_%g" % h, 2, glow_cyan, (-3.2, y - 0.2, 13.97), (4.0, h, 0.02))
    for i, w in enumerate(sizes):
        add("LineV_W_%g" % w, 2, glow_white, (2.6 + 0.5 * i, 1.9, 13.97), (w, 1.6, 0.02))
    for i, w in enumerate([0.006, 0.01, 0.015]):
        add("Pole_%g" % w, 2, pole, (-2.2 + 0.4 * i, 1.5, 7.0), (w, 3.0, w))
    for i in range(3):
        add("Rail%d" % i, 2, rail, (1.9, 0.75 + 0.12 * i, 5.0), (1.6, 0.008, 0.008))
    for i in range(12):
        add("Slat%d" % i, 2, slat, (2.4 + 0.05 * i, 1.0, 10.0), (0.02, 2.0, 0.02))
    add("MetalBall", 1, metal, (-0.6, 0.35, 9.0), (0.5, 0.5, 0.5))
    scene["objects"] = objects

    env = dict(base["environment"])
    env["skybox"] = "builtin:sky"
    post = dict(env.get("postProcess", {}))
    post.update({"taaEnabled": True, "bloomEnabled": False, "blurEnabled": False, "dofEnabled": False, "motionBlurEnabled": False})
    env["postProcess"] = post
    shadow = dict(env.get("shadow", {}))
    shadow["distance"] = 30.0
    env["shadow"] = shadow
    scene["environment"] = env
    scene["lights"] = [dict(base["lights"][0], direction=[-0.5, -0.6, 0.6])]

    yaw, pitch = look(EYE, (0.0, 1.6, 10.0))
    scene["camera"] = dict(base["camera"], position=list(EYE), yaw=yaw, pitch=pitch)
    save("Tsr.json", scene)


if __name__ == "__main__":
    main()
