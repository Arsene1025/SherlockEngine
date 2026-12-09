# 검 궤적 테스트 씬 생성 (docs/features/sword-trail/sword-trail-plan.html). 씬 하나로 띠 기하·보간·연기 셰이더를 다 봄.
#
#   SwordTrail.json   ParticleAll.json 의 바닥·카메라·조명만 남기고 (이미터는 뺌) 바닥을 청록색으로.
#                     SwordPivot (빈 오브젝트, 로컬 +Y = 칼날) 에 TrailRenderer + SwordSwing (Scripts/Tests). 자식으로 칼날·코등이·손잡이
#                     (늘인 상자). 스윙마다 새 띠 — 0.22 초 동안 230° 를 쓸고 0.2 초 쉼, 반대로 반복.
#                     쉬는 시간이 수명(0.35 초)보다 짧아 앞 띠가 사라지기 전에 다음 띠가 시작됨 (띠 끊기 검사).
#                     카메라는 참고 화면처럼 비스듬히 위에서 내려다봄.
#
# 검증 실행 예 (재생 + 고정 시간 → 실행마다 같은 화면):
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=SwordTrail.json --play=1 --frame-dt=0.0166667
#                      --particle-step=0.0166667 --exit-after=50 --screenshot=<png>        (--trails=0 이면 궤적 없음)
# 실행: python make_sword_trail_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀. 기존 씬은 고치지 않음)
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SCENES = os.path.normpath(os.path.join(HERE, "..", "..", "Assets", "Scenes"))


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
    base = load("ParticleAll.json")
    scene = dict(base)

    # 바닥만 남김 (헬멧 메시·재질은 쓰지 않으므로 뺌)
    floor_mesh = next(m for m in base["meshes"] if m.get("type") == "plane")
    floor_material = dict(next(m for m in base["materials"] if m["name"] == "Floor"))
    floor_material["baseColor"] = [0.06, 0.3, 0.42, 1.0]
    metal = dict(floor_material, name="SwordTrail/Blade", albedoTexture="", baseColor=[0.8, 0.82, 0.85, 1.0], metallic=0.6, roughness=0.3)
    dark = dict(floor_material, name="SwordTrail/Grip", albedoTexture="", baseColor=[0.08, 0.06, 0.05, 1.0], metallic=0.0, roughness=0.7)
    scene["materials"] = [floor_material, metal, dark]
    cube = {"a": 0, "b": 0, "color": [1.0, 1.0, 1.0, 1.0], "params": [1.0, 0.0, 0.0, 0.0], "type": "cube"}
    scene["meshes"] = [floor_mesh, cube]

    floor = next(o for o in base["objects"] if o["name"] == "Floor")
    camera = next(o for o in base["objects"] if o["name"] == "Main Camera")
    floor = dict(floor, mesh=0, material=0)
    objects = [floor, camera]

    def add(name, mesh=-1, material=-1, position=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0), parent=None, components=None):
        obj = {"id": max(o["id"] for o in objects) + 1, "material": material, "mesh": mesh, "name": name, "position": list(position),
               "rotation": list(rotation), "scale": list(scale)}
        if parent is not None:
            obj["parent"] = parent   # 씬 파일의 parent 는 오브젝트 id 가 아니라 objects 배열 순번
        if components:
            obj["components"] = components
        objects.append(obj)
        return len(objects) - 1   # 배열 순번 (parent 에 씀)

    # 기본값은 Scene/TrailRenderer.h 와 같음 (씬 파일에 다 적어 두어 기본값이 바뀌어도 이 씬은 그대로)
    trail = {"type": "TrailRenderer", "enabled": True, "start": [0.0, 0.35, 0.0], "end": [0.0, 1.3, 0.0], "emitting": True,
             "lifetime": 0.35, "minDistance": 0.005, "subdivLength": 0.03, "maxSections": 512, "breakDistance": 2.0,
             "color": [0.85, 0.93, 1.0], "intensity": 1.2, "opacity": 0.7, "blendMode": 1, "headGlow": 2.5, "streaks": 28.0,
             "erosion": 0.85, "drift": [0.0, 0.25, 0.0], "softness": 0.1}
    swing = {"type": "SwordSwing", "enabled": True, "swingAngle": 230.0, "swingTime": 0.22, "holdTime": 0.2, "tilt": 35.0,
             "heading": 25.0, "trailTail": 0.03}
    pivot = add("SwordPivot", position=(0.0, 1.1, 0.0), rotation=(math.radians(35.0), math.radians(25.0), 0.0), components=[trail, swing])
    add("Blade", 1, 1, (0.0, 0.82, 0.0), scale=(0.045, 0.98, 0.012), parent=pivot)
    add("Guard", 1, 2, (0.0, 0.31, 0.0), scale=(0.2, 0.03, 0.05), parent=pivot)
    add("Grip", 1, 2, (0.0, 0.15, 0.0), scale=(0.032, 0.3, 0.032), parent=pivot)
    scene["objects"] = objects

    # 카메라: 오른쪽 앞 위에서 피벗 쪽으로 비스듬히
    position = [2.4, 2.6, -3.4]
    yaw, pitch = look(position, [0.0, 1.0, 0.2])
    scene["camera"] = dict(base["camera"], position=position, yaw=yaw, pitch=pitch)
    camera["position"] = position
    camera["rotation"] = [pitch, yaw, 0.0]
    save("SwordTrail.json", scene)


if __name__ == "__main__":
    main()
