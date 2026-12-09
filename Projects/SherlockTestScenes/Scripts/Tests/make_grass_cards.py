# 먼 풀 카드 메시 생성 (docs/features/foliage-billboard-lod/foliage-billboard-lod-plan.html).
#
#   Models/GrassCards01/grass_cards.gltf (+ .bin)
#     풀 glTF(Models/GrassMedium01/grass_medium_01.gltf)의 덤불 메시마다 "교차 판" 메시 하나.
#     판 CARD_PLANES(2) 장을 세로축으로 180°/CARD_PLANES 씩 돌려 겹쳐 세움. 판마다 앞·뒷면 두 장이라 덤불당 삼각형 4 × CARD_PLANES = 8 개.
#     크기는 덤불 메시의 정점 경계 상자 (가로 = x·z 폭 중 큰 쪽 × WIDTH_SCALE(0.7), 세로 = y 범위, 가운데 = 상자 중심의 x·z, 바닥 = 최소 y).
#     UV 는 풀 텍스처 아래쪽에 미리 구워져 있는 덤불 그림 다섯 장(SPRITES) 중 가로세로 비가 가장 가까운 것을 판에 맞게 늘이거나 누름
#     (FIT = stretch. crop 은 시험해 봤으나 덤불 가운데의 빽빽한 부분만 남아 더 진해짐). 노멀·ARM 텍스처도 같은 자리에 같은 그림이
#     있으므로 카드는 풀 재질을 그대로 씀 (엔진의 메시 LOD 는 오브젝트의 재질로 먼 메시를 그림).
#     노멀은 판 노멀을 위로 기울인 것 (TILT 0.4, 풀 메시 노멀이 평균 y 0.2~0.5). 탄젠트는 엔진 로더가 UV 로 계산 (풀 glTF 와 같음).
#     WIDTH_SCALE·TILT 는 기본 카메라에서 먼 풀 띠의 평균 색이 메시와 맞도록 고른 값 (docs/report/foliage-lod-before-after.html).
#   메시 번호 = CARD_NAMES 순서 (make_foliage_test_scene.py 의 GRASS_NAMES 와 같은 순서).
#
# 실행: python make_grass_cards.py  (이 파일 기준으로 ../../Assets/Models/GrassCards01 에 씀). 시드·난수 없음 — 다시 실행해도 같은 파일.
import json
import math
import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "Assets"))
GRASS_GLTF = os.path.join(ASSETS, "Models", "GrassMedium01", "grass_medium_01.gltf")
OUT_DIR = os.path.join(ASSETS, "Models", "GrassCards01")
OUT_NAME = "grass_cards"

CARD_NAMES = ["tall_a", "tall_b", "tall_c", "small_a", "small_b", "mid_a", "mid_b", "mid_c"]
CARD_PLANES = int(os.environ.get("CARD_PLANES", "2"))            # 판 수 (2 = 90° 십자, 3 = 60° 별)
WIDTH_SCALE = float(os.environ.get("CARD_WIDTH", "0.7"))          # 판 가로 = 덤불 폭 × 이 값
TILT = float(os.environ.get("CARD_TILT", "0.4"))                  # 노멀 = normalize(판 노멀 + 위 × TILT). 0 = 판에 수직
FIT = os.environ.get("CARD_FIT", "stretch")                       # 판과 그림의 비가 다를 때: stretch = 그림 전체를 늘이거나 누름, crop = 가운데(가로)·아래(세로)를 판 비로 잘라 씀
SIDE_GAP = 0.001         # 앞·뒷면 판 사이 간격 (메시 단위, 덤불 크기 2.4~3.8 배라 월드 약 3 mm)
TEXTURE_SIZE = 1024      # grass_medium_01_diff_alpha_1k.png
INSET = 2                # 그림 경계에서 안쪽으로 줄이는 텍셀 수 (먼 밉에서 옆 그림이 번져 들어오는 것을 줄임)

# 덤불 그림의 픽셀 사각형 (x0, y0, x1, y1), 위에서 아래로 잰 y. 알파 > 0.5 의 행·열 분포를 보고 정함 —
# 위 줄 두 장은 위쪽 잎 조각(y < 760)을, 아래 줄 세 장은 바닥 밑 번짐 줄무늬(y > 1006)를 뺌.
SPRITES = {
    "A": (200, 762, 490, 905),   # 위 줄 왼쪽 (넓은 덤불)
    "B": (605, 776, 800, 878),   # 위 줄 오른쪽
    "C": (33, 893, 206, 1004),   # 아래 줄 왼쪽 (가장 좁음)
    "D": (250, 910, 515, 1006),  # 아래 줄 가운데 (가장 납작)
    "E": (590, 890, 808, 1006),  # 아래 줄 오른쪽
}


def grass_bounds():
    """풀 glTF 의 노드 이름 접미사(tall_a …) → 메시 POSITION 의 최소·최대."""
    with open(GRASS_GLTF, encoding="utf-8") as f:
        g = json.load(f)
    out = {}
    for node in g["nodes"]:
        if "mesh" not in node:
            continue
        name = node["name"]
        for suffix in CARD_NAMES:
            if name == f"grass_medium_01_{suffix}_LOD0":
                prim = g["meshes"][node["mesh"]]["primitives"][0]
                acc = g["accessors"][prim["attributes"]["POSITION"]]
                out[suffix] = (acc["min"], acc["max"])
    missing = [n for n in CARD_NAMES if n not in out]
    assert not missing, missing
    return out


def pick_sprite(aspect):
    """가로세로 비(로그 거리)가 가장 가까운 그림."""
    def sprite_aspect(r):
        return (r[2] - r[0]) / (r[3] - r[1])
    return min(SPRITES, key=lambda k: abs(math.log(sprite_aspect(SPRITES[k]) / aspect)))


def card(mn, mx, rect):
    """교차 판 메시: (위치, 노멀, UV) 정점 목록과 인덱스 목록."""
    cx, cz = (mn[0] + mx[0]) * 0.5, (mn[2] + mx[2]) * 0.5
    half = max(mx[0] - mn[0], mx[2] - mn[2]) * 0.5 * WIDTH_SCALE
    y0, y1 = mn[1], mx[1]
    x0, ty0, x1, ty1 = rect[0] + INSET, rect[1] + INSET, rect[2] - INSET, rect[3] - INSET
    if FIT == "crop":
        want = (2.0 * half) / (y1 - y0)            # 판의 가로/세로
        have = (x1 - x0) / (ty1 - ty0)
        if want < have:                           # 판이 더 좁음: 가운데를 판 비만큼
            w = (ty1 - ty0) * want
            x0, x1 = (x0 + x1 - w) * 0.5, (x0 + x1 + w) * 0.5
        else:                                     # 판이 더 납작함: 바닥(뿌리)을 남기고 위를 자름
            ty0 = ty1 - (x1 - x0) / want
    u0, v0 = x0 / TEXTURE_SIZE, ty0 / TEXTURE_SIZE
    u1, v1 = x1 / TEXTURE_SIZE, ty1 / TEXTURE_SIZE
    verts, indices = [], []
    def tilted(nx, nz):
        length = math.sqrt(nx * nx + TILT * TILT + nz * nz)
        return (nx / length, TILT / length, nz / length)

    for p in range(CARD_PLANES):
        a = math.pi * p / CARD_PLANES
        dx, dz = math.cos(a), math.sin(a)
        nx, nz = -dz, dx   # 판 방향 × 위 — (p1−p0)×(p2−p0) 와 같은 쪽이라 glTF 의 반시계 앞면과 맞음
        # 앞면 판과 뒷면 판(감기 반대)을 SIDE_GAP 만큼 띄워 둘 다 둠. 어느 쪽에서 보든 가까운 판이 앞면이라 PS 가 노멀을 뒤집지 않고,
        # 노멀을 위로 기울일 수 있음 (풀 메시 노멀은 평균 y 0.2~0.5 로 위를 봄). 판 하나에 양면 노멀만 두면 뒷면에서 뒤집힌 노멀이 아래를 봄.
        for side in (1.0, -1.0):
            ox, oz = nx * side * SIDE_GAP * 0.5, nz * side * SIDE_GAP * 0.5
            n = tilted(nx * side, nz * side)
            base = len(verts)
            verts += [
                ((cx - dx * half + ox, y0, cz - dz * half + oz), n, (u0, v1)),   # 왼쪽 아래
                ((cx + dx * half + ox, y0, cz + dz * half + oz), n, (u1, v1)),   # 오른쪽 아래
                ((cx + dx * half + ox, y1, cz + dz * half + oz), n, (u1, v0)),   # 오른쪽 위
                ((cx - dx * half + ox, y1, cz - dz * half + oz), n, (u0, v0)),   # 왼쪽 위
            ]
            if side > 0:
                indices += [base, base + 1, base + 2, base, base + 2, base + 3]
            else:
                indices += [base, base + 2, base + 1, base, base + 3, base + 2]
    return verts, indices


def write():
    bounds = grass_bounds()
    blob = bytearray()
    accessors, views, meshes, nodes = [], [], [], []

    def add_view(data, target):
        while len(blob) % 4:
            blob.append(0)
        views.append({"buffer": 0, "byteOffset": len(blob), "byteLength": len(data), "target": target})
        blob.extend(data)
        return len(views) - 1

    for i, name in enumerate(CARD_NAMES):
        mn, mx = bounds[name]
        aspect = max(mx[0] - mn[0], mx[2] - mn[2]) / (mx[1] - mn[1])
        sprite = pick_sprite(aspect)
        verts, indices = card(mn, mx, SPRITES[sprite])
        pos = b"".join(struct.pack("<3f", *v[0]) for v in verts)
        nor = b"".join(struct.pack("<3f", *v[1]) for v in verts)
        uv = b"".join(struct.pack("<2f", *v[2]) for v in verts)
        idx = b"".join(struct.pack("<H", k) for k in indices)
        first = len(accessors)
        xs, ys, zs = [v[0][0] for v in verts], [v[0][1] for v in verts], [v[0][2] for v in verts]
        accessors.append({"bufferView": add_view(pos, 34962), "componentType": 5126, "count": len(verts), "type": "VEC3",
                          "min": [min(xs), min(ys), min(zs)], "max": [max(xs), max(ys), max(zs)]})
        accessors.append({"bufferView": add_view(nor, 34962), "componentType": 5126, "count": len(verts), "type": "VEC3"})
        accessors.append({"bufferView": add_view(uv, 34962), "componentType": 5126, "count": len(verts), "type": "VEC2"})
        accessors.append({"bufferView": add_view(idx, 34963), "componentType": 5123, "count": len(indices), "type": "SCALAR"})
        meshes.append({"name": f"grass_card_{name}", "primitives": [{
            "attributes": {"POSITION": first, "NORMAL": first + 1, "TEXCOORD_0": first + 2}, "indices": first + 3, "material": 0}]})
        nodes.append({"name": f"grass_card_{name}", "mesh": i})
        print(f"{i} {name}: aspect {aspect:.2f} -> sprite {sprite}, {len(indices) // 3} triangles")

    gltf = {
        "asset": {"version": "2.0", "generator": "make_grass_cards.py"},
        "scene": 0,
        "scenes": [{"name": "Scene", "nodes": list(range(len(nodes)))}],
        "nodes": nodes,
        "meshes": meshes,
        # 재질은 자리만 채움 (씬은 풀 재질을 씀). 텍스처 없음.
        "materials": [{"name": "GrassCards", "doubleSided": True, "alphaMode": "MASK", "alphaCutoff": 0.5,
                       "pbrMetallicRoughness": {"baseColorFactor": [1, 1, 1, 1], "metallicFactor": 0.0, "roughnessFactor": 1.0}}],
        "accessors": accessors,
        "bufferViews": views,
        "buffers": [{"uri": f"{OUT_NAME}.bin", "byteLength": len(blob)}],
    }
    os.makedirs(OUT_DIR, exist_ok=True)
    with open(os.path.join(OUT_DIR, f"{OUT_NAME}.bin"), "wb") as f:
        f.write(blob)
    with open(os.path.join(OUT_DIR, f"{OUT_NAME}.gltf"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(gltf, f, indent=1)
        f.write("\n")
    print("wrote", os.path.join(OUT_DIR, f"{OUT_NAME}.gltf"), len(blob), "bytes")


if __name__ == "__main__":
    write()
