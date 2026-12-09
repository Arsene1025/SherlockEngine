# 풀·돌 인스턴싱 예제 씬 생성 (docs/study/instancing-study.html, docs/study/gpu-culling-study.html).
#
#   InstancingFoliage.json  숲 바닥 판 위에 풀 덤불 약 1만 개와 이끼 돌 150 개를 흩뿌린 야외 씬.
#     에셋 (모두 Poly Haven, CC0 — 각 폴더의 LICENSE.txt):
#       Models/GrassMedium01/grass_medium_01.gltf   풀 덤불 17 종 중 tall·small·mid 8 종 (290 ~ 2287 삼각형).
#           내려받은 glTF 는 알파가 빠진 jpg 라서, 따로 받은 알파 맵을 합친 RGBA png 로 바꾸고 alphaMode 를 BLEND → MASK
#           (cutoff 0.5) 로 고침. 블렌딩 재질은 배치에서 빠지므로 컷아웃이어야 인스턴싱됨.
#       Models/RockMossSet01/rock_moss_set_01.gltf  이끼 돌 6 종 (5000 ~ 16548 삼각형)
#       Textures/ForrestGround01/                   바닥 (2 m 타일, diff·nor_gl·arm)
#     같은 모델 메시는 씬에서 공유되므로 (Scene::FindModelMesh) 메시·재질이 같은 오브젝트끼리 배치가 됨 → 풀 8 + 돌 6 = 배치 14 개
#     (컬링 뒤 연속 구간이면 뷰마다 더 쪼개지지 않음). 풀 재질은 castShadows 를 꺼서 그림자를 받기만 함 — 켜면 CSM 4 단이
#     풀 약 1 천만 삼각형을 단마다 다시 그려 그림자 패스가 GPU 시간의 대부분이 됨 (Release D3D12 측정 12 ms → 끄면 약 2 ms).
#     돌은 일반 인스턴스 그림자. 풀 그림자 비교: GRASS_SHADOWS = True 로 다시 생성.
#     배치 비교: --instancing=0/1, --gpu-culling=1 --verify-gpu-culling=1.
#     먼 풀 카드 (docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html): GRASS_CARDS 면 풀 메시 항목마다 farMesh(같은 종류의 카드 메시,
#     Models/GrassCards01 — make_grass_cards.py 로 먼저 생성)·farDistance(GRASS_CARD_DISTANCE m)를 씀. 비교: --mesh-lod=0/1.
#
#   InstancingFoliageMoving1.json / InstancingFoliageMoving10.json  위 씬에서 오브젝트의 1 % / 10 % 가 움직이는 변형
#     (그리기 목록 캐시 측정·검증, docs/features/draw-list-cache/draw-list-cache-plan.html). 움직이는 것의 절반은 Rotator 를 직접 붙인 풀·돌
#     (컴포넌트가 있어 매 프레임 다시 계산하는 경로), 나머지 절반은 Rotator 가 붙은 축(Pivot) 8 개의 자식으로 옮긴 풀·돌
#     (자기에게는 컴포넌트가 없고 부모의 Transform 이 바뀌어 움직이는 경로). 자식은 월드 자리가 같도록 축 기준 로컬 위치로 바꿈.
#     재생(--play=1) 중에만 움직임. InstancingFoliage.json 을 읽어 만드므로 그것을 먼저 생성.
#
# 배치는 시드 고정 난수라 다시 실행해도 같은 씬이 나옴.
# 실행: python make_foliage_test_scene.py         (이 파일 기준으로 ../../Assets/Scenes 에 씀)
#       python make_foliage_test_scene.py moving  (움직이는 변형 둘)
import json
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "Assets"))
SCENES = os.path.join(ASSETS, "Scenes")

GRASS_PATH = "Models\\GrassMedium01\\grass_medium_01.gltf"
ROCK_PATH = "Models\\RockMossSet01\\rock_moss_set_01.gltf"
GRASS_NAMES = ["tall_a", "tall_b", "tall_c", "small_a", "small_b", "mid_a", "mid_b", "mid_c"]   # large(4~6 천 삼각형)·tiny 는 뺌
FIELD = 50.0          # 돌을 뿌리는 정사각형 한 변 (m)
GRASS_FIELD = 40.0    # 풀을 뿌리는 정사각형 한 변 (m)
GROUND = 90.0         # 바닥 판 한 변 (m)
GRASS_TRIES = 16000   # 후보 수. 밀도 맵으로 걸러 약 1만 개
ROCK_COUNT = 150
SEED = 20261202
GRASS_SHADOWS = False   # 풀이 그림자를 드리울지 (재질 castShadows)
GRASS_CARDS = True      # 먼 풀을 카드로 (메시 LOD)
GRASS_CARD_DISTANCE = 15.0
CARD_PATH = "Models\\GrassCards01\\grass_cards.gltf"
CARD_NAMES = ["tall_a", "tall_b", "tall_c", "small_a", "small_b", "mid_a", "mid_b", "mid_c"]   # make_grass_cards.py 의 메시 순서


def load(name):
    with open(os.path.join(SCENES, name), encoding="utf-8-sig") as f:
        return json.load(f)


def save(name, scene):
    text = json.dumps(scene, indent=2, ensure_ascii=False)
    with open(os.path.join(SCENES, name), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(text + "\n")
    print("wrote", name, len(scene["objects"]), "objects")


def gltf_meshes(rel_path):
    """glTF 의 메시 번호 → (노드 이름, POSITION 최소·최대). 엔진은 meshes 배열 순서 그대로 번호를 매김 (변환 실패가 없을 때)."""
    path = os.path.join(ASSETS, rel_path)
    with open(path, encoding="utf-8") as f:
        g = json.load(f)
    out = {}
    for node in g["nodes"]:
        if "mesh" not in node:
            continue
        prim = g["meshes"][node["mesh"]]["primitives"][0]
        acc = g["accessors"][prim["attributes"]["POSITION"]]
        out[node["mesh"]] = (node["name"], acc["min"], acc["max"])
    return out


def material(name, **fields):
    m = {"albedoSrgb": True, "albedoTexture": "", "alphaCutoff": 0.0, "baseColor": [1.0, 1.0, 1.0, 1.0], "doubleSided": False,
         "emissive": [0.0, 0.0, 0.0], "emissiveTexture": "", "metallic": 0.0, "metallicRoughnessTexture": "", "name": name,
         "normalStrength": 1.0, "normalTexture": "", "occlusionStrength": 1.0, "occlusionTexture": "", "roughness": 1.0,
         "sampler": 2, "unlit": False, "uvScale": [1.0, 1.0], "wireframe": False}
    m.update(fields)
    if m.get("castShadows", True):
        m.pop("castShadows", None)   # 엔진도 기본값(켬)이면 키를 쓰지 않음
    return m


def density(x, z, blobs):
    """풀 밀도 0..1: 무리(가우스 덩어리) 몇 개의 합 + 바탕 0.4. 가운데 길 하나는 비움."""
    d = 0.4
    for bx, bz, r, w in blobs:
        d += w * math.exp(-((x - bx) ** 2 + (z - bz) ** 2) / (r * r))
    path = abs(x - 6.0 * math.sin(z * 0.08))   # 구불구불한 맨땅 길 (카메라 쪽에서 안쪽으로)
    if path < 1.2:
        d *= 0.05
    return min(d, 1.0)


def make():
    base = load("DamagedHelmet.json")   # IBL·톤매핑 환경을 가져옴 (Cubemap 샘플)
    scene = {k: v for k, v in base.items() if k not in ("objects", "materials", "meshes", "lights")}
    scene["environment"]["shadow"]["distance"] = 40.0
    scene["environment"]["shadow"]["orthoSize"] = 30.0
    scene["environment"]["iblIntensity"] = 0.6
    scene["ambientColor"] = [0.03, 0.035, 0.04]
    scene["lights"] = [{"attenuation": [1.0, 0.7, 1.8], "castShadows": True, "color": [1.0, 0.95, 0.85], "direction": [0.45, -0.6, 0.55],
                        "innerConeCos": 0.9238795, "intensity": 1.5, "outerConeCos": 0.8660254, "position": [0.0, 10.0, -10.0],
                        "range": 50.0, "type": 0}]
    scene["camera"] = {"pitch": 0.16, "position": [-3.0, 1.8, -24.0], "yaw": 0.12}

    grass_meshes = gltf_meshes(GRASS_PATH)
    rock_meshes = gltf_meshes(ROCK_PATH)
    grass_pick = [i for i, (n, _, _) in grass_meshes.items() if any(n == f"grass_medium_01_{s}_LOD0" for s in GRASS_NAMES)]
    assert len(grass_pick) == len(GRASS_NAMES), grass_pick
    rock_pick = sorted(rock_meshes)

    # 메시: 0 바닥, 그다음 풀 8 종, 돌 6 종 (모델 메시는 경로 + meshIndex 로 공유)
    meshes = [{"a": 31, "b": 31, "color": [1, 1, 1, 1], "params": [GROUND, GROUND, 0.0, 0.0], "type": "plane"}]
    grass_mesh_slot = {}
    for i in grass_pick:
        grass_mesh_slot[i] = len(meshes)
        meshes.append({"meshIndex": i, "path": GRASS_PATH, "type": "model"})
    rock_mesh_slot = {}
    for i in rock_pick:
        rock_mesh_slot[i] = len(meshes)
        meshes.append({"meshIndex": i, "path": ROCK_PATH, "type": "model"})
    if GRASS_CARDS:
        # 카드 메시는 돌 뒤에 붙임 (앞 항목 번호가 바뀌지 않게). 풀 항목이 같은 종류의 카드를 가리킴.
        for i in grass_pick:
            name = grass_meshes[i][0][len("grass_medium_01_"):-len("_LOD0")]
            meshes[grass_mesh_slot[i]]["farMesh"] = len(meshes)
            meshes[grass_mesh_slot[i]]["farDistance"] = GRASS_CARD_DISTANCE
            meshes.append({"meshIndex": CARD_NAMES.index(name), "path": CARD_PATH, "type": "model"})
    scene["meshes"] = meshes

    # 재질: 텍스처 이름은 모델 이미지 이름 규칙 "모델이름/번호 uri" (GltfImporter 의 ImageName)
    scene["materials"] = [
        material("ForestGround", albedoTexture="asset:Textures\\ForrestGround01\\forrest_ground_01_diff_1k.jpg",
                 normalTexture="asset:Textures\\ForrestGround01\\forrest_ground_01_nor_gl_1k.jpg",
                 metallicRoughnessTexture="asset:Textures\\ForrestGround01\\forrest_ground_01_arm_1k.jpg",
                 occlusionTexture="asset:Textures\\ForrestGround01\\forrest_ground_01_arm_1k.jpg",
                 uvScale=[GROUND / 2.0, GROUND / 2.0]),
        material("GrassMedium01", albedoTexture="grass_medium_01/1 textures/grass_medium_01_diff_alpha_1k.png",
                 normalTexture="grass_medium_01/0 textures/grass_medium_01_nor_gl_1k.jpg",
                 metallicRoughnessTexture="grass_medium_01/2 textures/grass_medium_01_arm_1k.jpg",
                 alphaCutoff=0.5, doubleSided=True, castShadows=GRASS_SHADOWS),
        material("RockMossSet01", albedoTexture="rock_moss_set_01/1 textures/rock_moss_set_01_diff_1k.jpg",
                 normalTexture="rock_moss_set_01/0 textures/rock_moss_set_01_nor_gl_1k.jpg",
                 metallicRoughnessTexture="rock_moss_set_01/2 textures/rock_moss_set_01_rough_1k.jpg",
                 doubleSided=True),
    ]
    MAT_GROUND, MAT_GRASS, MAT_ROCK = 0, 1, 2

    rng = random.Random(SEED)
    half = FIELD * 0.5
    blobs = [(rng.uniform(-half, half), rng.uniform(-half, half), rng.uniform(3.0, 9.0), rng.uniform(0.5, 1.0)) for _ in range(14)]

    objects = [{"id": 1, "material": MAT_GROUND, "mesh": 0, "name": "Ground", "position": [0.0, 0.0, 0.0],
                "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0]}]
    next_id = 2

    # 돌 먼저 (풀이 돌 속에서 자라지 않게 자리를 기억)
    rocks = []
    for k in range(ROCK_COUNT):
        i = rock_pick[k % len(rock_pick)]
        x, z = rng.uniform(-half, half), rng.uniform(-half, half)
        big = k < 12
        s = rng.uniform(0.6, 1.1) if big else rng.uniform(0.12, 0.45)
        _, mn, mx = rock_meshes[i]
        radius = max(mx[0] - mn[0], mx[2] - mn[2]) * 0.5 * s
        y = -mn[1] * s - (mx[1] - mn[1]) * s * rng.uniform(0.15, 0.35)   # 밑을 조금 묻음
        rocks.append((x, z, radius * 0.8))
        objects.append({"id": next_id, "material": MAT_ROCK, "mesh": rock_mesh_slot[i], "name": f"Rock_{k}",
                        "position": [round(x, 3), round(y, 3), round(z, 3)],
                        "rotation": [round(rng.uniform(-0.15, 0.15), 3), round(rng.uniform(0.0, 6.283), 3), round(rng.uniform(-0.15, 0.15), 3)],
                        "scale": [round(s, 3)] * 3})
        next_id += 1

    grass_count = 0
    for k in range(GRASS_TRIES):
        x, z = rng.uniform(-GRASS_FIELD * 0.5, GRASS_FIELD * 0.5), rng.uniform(-GRASS_FIELD * 0.5, GRASS_FIELD * 0.5)
        if rng.random() > density(x, z, blobs):
            continue
        if any((x - rx) ** 2 + (z - rz) ** 2 < rr * rr for rx, rz, rr in rocks):
            continue
        i = grass_pick[rng.randrange(len(grass_pick))]
        s = rng.uniform(2.4, 3.8)
        objects.append({"id": next_id, "material": MAT_GRASS, "mesh": grass_mesh_slot[i], "name": f"Grass_{grass_count}",
                        "position": [round(x, 3), 0.0, round(z, 3)],
                        "rotation": [0.0, round(rng.uniform(0.0, 6.283), 3), 0.0],
                        "scale": [round(s, 3)] * 3})
        next_id += 1
        grass_count += 1

    scene["objects"] = objects
    print("grass", grass_count, "rocks", ROCK_COUNT)
    save("InstancingFoliage.json", scene)


def make_moving(percent, pivots=8):
    scene = load("InstancingFoliage.json")
    objects = scene["objects"]
    rng = random.Random(SEED + percent)
    candidates = [i for i, o in enumerate(objects) if o["name"] != "Ground"]
    moving = rng.sample(candidates, round(len(objects) * percent / 100.0))
    direct, grouped = moving[: len(moving) // 2], moving[len(moving) // 2:]
    for i in direct:
        objects[i]["components"] = [{"type": "Rotator", "enabled": True, "degreesPerSecond": [0.0, rng.uniform(30.0, 120.0), 0.0]}]
    # 축: 묶인 오브젝트를 x 기준으로 나눠 무리마다 중심에 둠. 축은 메시 없는 빈 오브젝트 (배열 끝에 붙임).
    grouped.sort(key=lambda i: objects[i]["position"][0])
    next_id = max(o["id"] for o in objects) + 1
    for p in range(pivots):
        members = grouped[p * len(grouped) // pivots:(p + 1) * len(grouped) // pivots]
        if not members:
            continue
        cx = sum(objects[i]["position"][0] for i in members) / len(members)
        cz = sum(objects[i]["position"][2] for i in members) / len(members)
        pivot_index = len(objects)
        objects.append({"id": next_id, "material": -1, "mesh": -1, "name": f"Pivot_{p}", "position": [round(cx, 3), 0.0, round(cz, 3)],
                        "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0],
                        "components": [{"type": "Rotator", "enabled": True, "degreesPerSecond": [0.0, 10.0 + 5.0 * p, 0.0]}]})
        next_id += 1
        for sibling, i in enumerate(members):
            o = objects[i]
            o["position"] = [round(o["position"][0] - cx, 3), o["position"][1], round(o["position"][2] - cz, 3)]
            o["parent"] = pivot_index
            o["sibling"] = sibling
    name = f"InstancingFoliageMoving{percent}.json"
    print(name, "direct", len(direct), "grouped", len(grouped))
    save(name, scene)


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "moving":
        make_moving(1)
        make_moving(10)
    else:
        make()
