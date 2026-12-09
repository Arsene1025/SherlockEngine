# 웅덩이 물 (SSR + 파동) 테스트 맵 생성 (docs/features/puddle-water/puddle-water-plan.html). 기존 씬은 고치지 않음.
#
#   PuddleWater.json  맵 하나. 30 m × 30 m 평평한 바닥 (원점 중심), 비 (웅덩이 양 0.8, 튐 끔), SSR 켬 (TAA 끔 — 지터 없는 그림).
#     표지 기둥 6 개: 발광 상자 0.2 × 2 × 0.2 m, 색이 다름. 꼭대기 (x, 2, z) 가 바닥에 비친 자리를 손으로 계산함 (계획 5장 반사 위치).
#     벽: z = 14 m, 폭 30 m · 높이 6 m. 창 (옅은 파랑 발광) 과 간판 (주황 발광).
#     금속 구: 반지름 0.7 m, 거칠기 0.05, 금속 1.
#     지붕: (−9, 3, 3) 에 6 × 0.2 × 6 m — 그 아래는 마른 바닥 (차폐 맵).
#     캐릭터: MasterChief_v5.5_walk (제자리 걷기 클립) 를 (1.5, 0, 3) 에 둠 (MasterChiefWalk.json 에서 오브젝트·재질을 가져옴).
#             WaterInteractor 를 붙임 (4단계).
#   시점 (--cam-look):
#     main   0,1.7,−4;0,0.6,8      웅덩이·기둥·벽·구가 한 화면 (스크린샷·디버그 뷰 24)
#     low    0,0.6,−4;0,0.4,8      낮은 시점 (스치는 각 — 거울에 가까운 반사)
#     top    1.5,6,−1;1.5,0,3      위에서 내려다봄 (파동·발 원, 디버그 뷰 25)
# 검증 실행 예:
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=PuddleWater.json --cam-look=0,1.7,-4;0,0.6,8 --rain-time=12
#                      --frame-dt=0.0166667 --exit-after=40 --screenshot=<png>   (--ssr=0 이면 끔, --debug-view=24 이면 SSR 진단 색)
# 실행: python make_puddle_water_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀)
import json
import math
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SCENES = os.path.normpath(os.path.join(HERE, "..", "..", "Assets", "Scenes"))

EYE = (0.0, 1.7, -4.0)
TARGET = (0.0, 0.6, 8.0)
# 표지 기둥 (x, z) 와 발광 색. 꼭대기 y = 2
PILLARS = [((-2.0, 1.0), (6.0, 1.2, 1.0)), ((2.0, 3.0), (1.0, 5.0, 1.5)), ((-2.5, 6.0), (1.2, 2.0, 6.0)),
           ((2.5, 8.0), (5.0, 4.5, 0.8)), ((-3.0, 11.0), (4.0, 1.0, 5.0)), ((3.0, 12.0), (1.0, 4.5, 4.5))]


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
    rain_scene = load("Rain.json")
    walk = load("MasterChiefWalk.json")
    scene = {k: base[k] for k in ("version", "ambientColor", "clearColor")}
    template = dict(base["materials"][0])
    materials = []
    meshes = [{"a": 1, "b": 1, "color": [1, 1, 1, 1], "params": [30.0, 30.0, 0.0, 0.0], "type": "plane"},   # 0 바닥 30 m
              {"a": 64, "b": 32, "color": [1, 1, 1, 1], "params": [0.7, 0.0, 0.0, 0.0], "type": "sphere"},  # 1 구 (반지름 0.7)
              {"a": 0, "b": 0, "color": [1, 1, 1, 1], "params": [1.0, 0.0, 0.0, 0.0], "type": "cube"}]      # 2 상자 (한 변 1)

    def material(name, color, emissive=(0.0, 0.0, 0.0), roughness=0.8, metallic=0.0):
        m = dict(template, name=name, baseColor=list(color) + [1.0], emissive=list(emissive), roughness=roughness, metallic=metallic)
        materials.append(m)
        return len(materials) - 1

    floor_material = material("Puddle/Floor", (0.22, 0.22, 0.23), roughness=0.8)
    pillar_materials = [material("Puddle/Marker%d" % i, (0.1, 0.1, 0.1), emissive=c) for i, (_, c) in enumerate(PILLARS)]
    wall_material = material("Puddle/Wall", (0.3, 0.27, 0.24), roughness=0.9)
    window_material = material("Puddle/Window", (0.05, 0.05, 0.05), emissive=(0.8, 1.2, 2.0), roughness=0.2)
    sign_material = material("Puddle/Sign", (0.1, 0.1, 0.1), emissive=(6.0, 2.5, 0.6))
    metal_material = material("Puddle/Metal", (0.95, 0.93, 0.88), roughness=0.05, metallic=1.0)
    roof_material = material("Puddle/Roof", (0.45, 0.32, 0.25), roughness=0.8)

    objects = []

    def add(name, mesh, mat, position, scale, rotation=(0.0, 0.0, 0.0), **extra):
        obj = {"id": len(objects) + 1, "material": mat, "mesh": mesh, "name": name, "position": list(position),
               "rotation": list(rotation), "scale": list(scale)}
        obj.update(extra)
        objects.append(obj)
        return obj

    add("Floor", 0, floor_material, (0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
    for i, ((x, z), _) in enumerate(PILLARS):
        add("Marker%d" % i, 2, pillar_materials[i], (x, 1.0, z), (0.2, 2.0, 0.2))
    add("Wall", 2, wall_material, (0.0, 3.0, 14.0), (30.0, 6.0, 0.5))
    for i, x in enumerate((-6.0, -2.0, 6.0)):
        add("Window%d" % i, 2, window_material, (x, 2.2, 13.7), (1.6, 1.4, 0.1))
    add("Sign", 2, sign_material, (2.0, 4.2, 13.7), (3.0, 0.8, 0.1))
    add("MetalSphere", 1, metal_material, (-0.8, 0.7, 5.0), (1.0, 1.0, 1.0))
    add("Roof", 2, roof_material, (-9.0, 3.0, 3.0), (6.0, 0.2, 6.0))
    for i, (dx, dz) in enumerate(((-2.8, -2.8), (2.8, -2.8), (-2.8, 2.8), (2.8, 2.8))):
        add("RoofPost%d" % i, 2, roof_material, (-9.0 + dx, 1.45, 3.0 + dz), (0.15, 2.9, 0.15))

    # 캐릭터: MasterChiefWalk.json 의 루트 (Animator) 와 자식 메시 넷을 옮겨 옴. parent 는 오브젝트 목록의 번호라 이 맵 기준으로 바꾸고,
    # 재질·메시 번호도 이 맵의 표로 옮김
    walk_objects = walk["objects"]
    root_index = next(i for i, o in enumerate(walk_objects) if o["name"].startswith("MasterChief_v5.5_walk"))
    family = [root_index] + [i for i, o in enumerate(walk_objects) if o.get("parent") == root_index]
    mesh_map = {}
    material_map = {}

    def remap(table, source, index, target):
        if index < 0:
            return index
        if index not in table:
            target.append(source[index])
            table[index] = len(target) - 1
        return table[index]

    index_map = {}
    for i in family:
        o = dict(walk_objects[i])
        o.pop("id", None)
        o["mesh"] = remap(mesh_map, walk["meshes"], o["mesh"], meshes)
        o["material"] = remap(material_map, walk["materials"], o["material"], materials)
        if "slotMaterials" in o:
            o["slotMaterials"] = [remap(material_map, walk["materials"], m, materials) for m in o["slotMaterials"]]
        if i == root_index:
            o["position"] = [1.5, 0.0, 3.0]
            o["rotation"] = [0.0, math.pi, 0.0]   # 카메라 쪽 (−Z) 을 봄
            components = [c for c in o.get("components", []) if c.get("type") != "WaterInteractor"]
            components.append({"type": "WaterInteractor", "enabled": True, "radius": 0.12, "strength": 1.0, "useFeet": True,
                               "footNames": "toebase", "contactHeight": 0.08})
            o["components"] = components
        else:
            o["parent"] = index_map[o["parent"]]
        o["id"] = len(objects) + 1
        index_map[i] = len(objects)
        objects.append(o)

    rain_object = next(o for o in rain_scene["objects"] if o["name"] == "Rain")
    rain = dict(next(c for c in rain_object["components"] if c["type"] == "Rain"))
    rain.update({"puddles": 0.8, "splashes": False, "wind": [0.0, 0.0, 0.0], "occlusionSize": 40.0})
    add("Rain", -1, -1, (0.0, 0.0, 0.0), (1.0, 1.0, 1.0), components=[rain])

    scene["materials"] = materials
    scene["meshes"] = meshes
    scene["objects"] = objects

    env = dict(rain_scene["environment"])   # 하늘 큐브·IBL·BRDF LUT (CubemapSampleBrdf.dds — 계획 8.1 의 숫자와 같은 LUT)
    env["iblIntensity"] = 0.35   # 흐린 비 오는 날 (반사가 눈에 띄게 어둡게)
    post = dict(env.get("postProcess", {}))
    post.update({"taaEnabled": False, "bloomEnabled": False, "blurEnabled": False, "motionBlurEnabled": False,
                 "ssrEnabled": True, "ssrIntensity": 1.0, "ssrMaxRoughness": 0.3, "ssrMaxDistance": 30.0, "ssrSteps": 48,
                 "ssrThickness": 0.3, "ssrEdgeFade": 0.1})
    env["postProcess"] = post
    shadow = dict(env.get("shadow", {}))
    shadow["distance"] = 40.0
    env["shadow"] = shadow
    scene["environment"] = env
    scene["lights"] = [dict(base["lights"][0], direction=[-0.4, -0.7, 0.6], intensity=0.6)]

    yaw, pitch = look(EYE, TARGET)
    scene["camera"] = dict(base["camera"], position=list(EYE), yaw=yaw, pitch=pitch)
    save("PuddleWater.json", scene)


if __name__ == "__main__":
    main()
