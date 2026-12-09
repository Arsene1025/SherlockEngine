# 피사계 심도 테스트 맵 생성 (docs/features/dof/dof-plan.html). 기존 씬은 고치지 않음.
#
#   DepthOfField.json  맵 하나. 카메라 (0, 1.4, 0) 에서 +Z 를 봄 (시점은 --cam-look, 화각은 --cam-fov=20 으로 계획 3.3 의 20° 표와 맞춤).
#     눈금 기둥: z = 1·2·4·8·16·32 m (중심 깊이). 화면 가로 위치를 기둥마다 다르게 둬 서로 가리지 않음 (20° 화각·씬 뷰 비율 1.65 기준
#                u = −0.8, −0.5, −0.25, +0.3, +0.55, +0.8). 폭 = 0.04 × 거리 (화면에서 약 50 px), 앞뒤 두께 0.05 m, 높이 3 m.
#     가는 막대: 0.6 m, 폭 1 cm (u ≈ +0.69) — 앞 필드가 뒤를 덮으며 번지는지.
#     Celeste: 4 m (초점 거리), −Z (카메라 쪽) 를 봄. 캐릭터 재질 맵(CharacterMaterials.json)의 재질·메시를 그대로 가져옴.
#     발광 구: 16~32 m 에 작은 구 여덟 (보케 원반).
#     먼 벽: 60 m (높이 8 m, 위로 하늘이 보임), 하늘 = builtin:sky.
#     후처리: DOF 켬 (f/1.4, 센서 24 mm, 수동 4 m, 빠르기 8, 반경 상한 16 px @720p, 고리 3), TAA 켬.
#             초점 오브젝트 칸에는 Celeste 의 ID 를 넣어 둠 (방식은 수동 — --dof-focus-mode=object 면 ID 로 Celeste 를 찾음).
#
# 검증 실행 예:
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=DepthOfField.json --cam-look=0,1.4,0;0,1.4,10 --cam-fov=20
#                      --frame-dt=0.0166667 --exit-after=40 --screenshot=<png>   (--debug-view=23 이면 CoC 색, --dof=0 이면 끔)
# 실행: python make_dof_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀)
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SCENES = os.path.normpath(os.path.join(HERE, "..", "..", "Assets", "Scenes"))

TAN_HALF_H = math.tan(math.radians(10.0)) * 1.65   # 20° 세로 화각, 씬 뷰 가로세로 비율 약 1.65 (730 × 443)
EYE = (0.0, 1.4, 0.0)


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
    yaw = math.atan2(dx, dz)
    pitch = -math.atan2(dy, math.hypot(dx, dz))
    return yaw, pitch


def main():
    base = load("CharacterMaterials.json")
    scene = {k: base[k] for k in ("version", "ambientColor", "clearColor")}
    materials = list(base["materials"])   # Celeste 의 슬롯 재질 번호를 그대로 쓰려고 전부 가져옴
    meshes = list(base["meshes"])         # 0 판 24 m, 1 구 (반지름 0.7), 2 상자 (한 변 1), 4 Celeste

    def material(name, color, emissive=(0.0, 0.0, 0.0), roughness=0.6):
        m = dict(materials[0], name=name, baseColor=list(color) + [1.0], emissive=list(emissive), roughness=roughness, metallic=0.0)
        materials.append(m)
        return len(materials) - 1

    pillar_colors = [(0.85, 0.3, 0.25), (0.9, 0.65, 0.2), (0.85, 0.85, 0.8), (0.3, 0.75, 0.35), (0.3, 0.55, 0.9), (0.7, 0.4, 0.85)]
    pillar_materials = [material("Dof/Pillar%d" % i, c) for i, c in enumerate(pillar_colors)]
    pole_material = material("Dof/Pole", (0.15, 0.15, 0.17), roughness=0.4)
    wall_material = material("Dof/Wall", (0.45, 0.47, 0.52), roughness=0.9)
    glow_material = material("Dof/Glow", (1.0, 0.9, 0.7), emissive=(24.0, 16.0, 8.0))
    scene["materials"] = materials
    scene["meshes"] = meshes

    floor = next(o for o in base["objects"] if o["name"] == "Floor")
    celeste = next(o for o in base["objects"] if o["name"] == "Celeste")
    objects = [dict(floor, position=[0.0, 0.0, 30.0], scale=[3.0, 1.0, 3.0])]   # 72 m × 72 m

    def add(name, mesh, mat, position, scale, rotation=(0.0, 0.0, 0.0)):
        objects.append({"id": max(o["id"] for o in objects) + 1, "material": mat, "mesh": mesh, "name": name, "position": list(position),
                        "rotation": list(rotation), "scale": list(scale)})

    # Celeste: 4 m, 카메라를 봄 (기본 자세가 −Z 를 봄)
    celeste_id = max(o["id"] for o in objects) + 1
    objects.append(dict(celeste, id=celeste_id, position=[0.0, celeste["position"][1], 4.0]))

    for i, (z, u) in enumerate([(1.0, -0.8), (2.0, -0.5), (4.0, -0.25), (8.0, 0.3), (16.0, 0.55), (32.0, 0.8)]):
        width = 0.04 * z
        add("Pillar%gm" % z, 2, pillar_materials[i], (u * z * TAN_HALF_H, 1.5, z), (width, 3.0, 0.05))
    add("Pole0.6m", 2, pole_material, (0.69 * 0.6 * TAN_HALF_H, 1.5, 0.6), (0.01, 3.0, 0.01))
    add("Wall60m", 2, wall_material, (0.0, 4.0, 60.0), (90.0, 8.0, 1.0))
    for i, (x, y, z) in enumerate([(-3.0, 2.4, 16.0), (-1.6, 2.9, 18.0), (-4.5, 3.3, 21.0), (-0.8, 3.6, 24.0),
                                   (-6.0, 4.1, 27.0), (-2.6, 4.5, 29.0), (-7.5, 3.0, 32.0), (-5.0, 5.0, 32.0)]):
        add("Glow%d" % i, 1, glow_material, (x, y, z), (0.12, 0.12, 0.12))
    scene["objects"] = objects

    env = dict(base["environment"])
    env["skybox"] = "builtin:sky"
    post = dict(env.get("postProcess", {}))
    post.update({"taaEnabled": True, "taaFeedback": 0.1, "bloomEnabled": False, "blurEnabled": False,
                 "dofEnabled": True, "dofFStop": 1.4, "dofSensorHeight": 24.0, "dofFocusMode": 0, "dofFocusDistance": 4.0,
                 "dofFocusPointX": 0.5, "dofFocusPointY": 0.5, "dofFocusObject": celeste_id, "dofFitObject": False, "dofFocusSpeed": 8.0,
                 "dofMaxRadius": 16.0, "dofRings": 3})
    env["postProcess"] = post
    shadow = dict(env.get("shadow", {}))
    shadow["distance"] = 40.0
    env["shadow"] = shadow
    scene["environment"] = env
    scene["lights"] = [dict(base["lights"][0], direction=[-0.4, -0.6, 0.7])]

    yaw, pitch = look(EYE, (0.0, 1.4, 10.0))
    scene["camera"] = dict(base["camera"], position=list(EYE), yaw=yaw, pitch=pitch)
    save("DepthOfField.json", scene)


if __name__ == "__main__":
    main()
