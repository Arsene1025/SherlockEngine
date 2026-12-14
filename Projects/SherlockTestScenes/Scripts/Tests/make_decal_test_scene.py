# 디퍼드 데칼 테스트 맵 생성 (docs/features/decal/decal-plan.html 5장). 기존 씬은 고치지 않음 (--add-decal 은 PuddleWater.json 에 덧붙임).
#
#   Decal.json  맵 하나. 20 m × 20 m 회색 유전체 바닥, 해 하나. 자리 A~F:
#     A 바닥   숫자 격자 데칼 (2, 0, 3) size (2, 1, 2). 계획 3.1 의 점 P = (2.5, ·, 2.6) 에 빨간 핀 (높이 0.8 m — 꼭대기가 상자 위로 나감).
#              격자 텍스처의 (0.75, 0.7) = 텍셀 (384, 358) 에 빨간 점이 있어 핀 밑동과 겹쳐야 함.
#              옆 (5, 0, 3) 에 겹친 얼룩 둘: 빨강 sortOrder 0, 파랑 sortOrder 1 (파랑이 위).
#     B 모서리 ㄱ자 벽 (x = −5.85 면, z = 4.2 면) 과 바닥에 걸친 화살표 데칼 — 벽 쪽은 각도 페이드로 사라져야 함.
#     C 금속   금 판 (금속성 1) 위 흰 페인트 데칼, 같은 데칼을 바닥 (4.5, 0, −2) 에도.
#     D 구     구 (반지름 0.7) 윗부분에 걸친 격자 데칼 — 곡면 페이드, 윤곽 깜빡임.
#     E 캐릭터 Celeste (CharacterMaterials.json 의 캐릭터 설정) 가 큰 얼룩 데칼 (상자 높이 3 m) 위에 섬. 앞의 기둥이 캐릭터 일부를 가리고
#              그 기둥 앞면에도 데칼. 2단계: 피부·머리카락은 깨끗 (옷에는 묻음), 4단계: 옷도 깨끗.
#     F 벽     균열 데칼 (기본색 + 노멀) — 노멀·거칠기는 3단계.
#   데칼 텍스처는 이 스크립트가 Assets/Textures/Decal/ 에 PNG 로 만듦 (격자·화살표·얼룩·균열 기본색·균열 노멀).
#   시점 (--cam-look):
#     main   0,7,-8;0,0,3            전체
#     a      2,2.5,0.8;2,0,3         A (핀과 격자의 빨간 점)
#     pair   5.2,2,1;5.2,0,3.2       A 옆 겹친 얼룩
#     b      -3.2,1.6,1.2;-5.6,0.2,3.6   B
#     c      3.25,2.2,-4.6;3.25,0,-2     C
#     d      -2,1.8,-4.2;-2,0.8,-2       D
#     e      -1.8,1.3,4;-2,0.9,7          E
#     inside -2.3,1.2,6;-2,0,7.5          E 의 바닥 데칼 상자 안 (카메라가 상자 안이어도 보여야 함)
#     f      2,1.5,6;2,1.3,8.85           F
#     g      6.5,2.6,4.6;6.5,0.9,8.4      G (런타임 데칼 풀, 6단계 — 재생해야 자국이 생김: --play --frame-dt=0.0166667)
# 검증 실행 예:
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=Decal.json --cam-look=0,7,-8;0,0,3 --exit-after=30 --screenshot=<png>
#                      (--decals=0 이면 데칼 패스를 건너뜀)
# 실행: python make_decal_test_scene.py            Decal.json 과 텍스처를 (다시) 만듦
#       python make_decal_test_scene.py --add-decal 지금 PuddleWater.json 을 그대로 두고 웅덩이 경계에 걸친 데칼 "Decal" 하나만 맨 뒤에 덧붙임.
#                                                   이미 있으면 바꾸지 않음
import json
import math
import os

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "Assets"))
SCENES = os.path.join(ASSETS, "Scenes")
TEXTURES = os.path.join(ASSETS, "Textures", "Decal")

GRID = "asset:Textures\\Decal\\DecalGrid.png"
ARROW = "asset:Textures\\Decal\\DecalArrow.png"
STAIN = "asset:Textures\\Decal\\DecalStain.png"
CRACK = "asset:Textures\\Decal\\DecalCrack.png"
CRACK_NORMAL = "asset:Textures\\Decal\\DecalCrackNormal.png"
HOLE = "asset:Textures\\Decal\\DecalBulletHole.png"
HOLE_NORMAL = "asset:Textures\\Decal\\DecalBulletHoleNormal.png"

P_POINT = (2.5, 2.6)   # 계획 3.1 의 점 P (x, z)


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


# ---- 텍스처 ----

def make_grid():
    """512² 숫자 격자: 4 × 4 칸, 칸마다 다른 색과 번호, 2 px 선. (0.75, 0.7) = 텍셀 (384, 358) 에 빨간 점 + 십자 (계획 3.1)."""
    size = 512
    image = Image.new("RGBA", (size, size), (0, 0, 0, 255))
    draw = ImageDraw.Draw(image)
    colors = [(230, 220, 200), (180, 200, 230), (200, 230, 180), (230, 190, 210)]
    try:
        font = ImageFont.truetype("arial.ttf", 64)
    except OSError:
        font = ImageFont.load_default()
    cell = size // 4
    for row in range(4):
        for col in range(4):
            x0, y0 = col * cell, row * cell
            draw.rectangle([x0, y0, x0 + cell - 1, y0 + cell - 1], fill=colors[(row + col) % 4] + (255,))
            draw.text((x0 + cell // 2, y0 + cell // 2), str(row * 4 + col), fill=(40, 40, 40, 255), font=font, anchor="mm")
    for i in range(5):
        p = min(i * cell, size - 2)
        draw.rectangle([p, 0, p + 1, size - 1], fill=(20, 20, 20, 255))
        draw.rectangle([0, p, size - 1, p + 1], fill=(20, 20, 20, 255))
    # 위쪽 (+Z) 표시: 위 가장자리 가운데 삼각형
    draw.polygon([(size // 2 - 24, 10), (size // 2 + 24, 10), (size // 2, 40)], fill=(20, 20, 20, 255))
    px, py = round(0.75 * size), round(0.7 * size)
    draw.ellipse([px - 6, py - 6, px + 6, py + 6], fill=(230, 20, 20, 255))
    draw.line([px - 20, py, px + 20, py], fill=(230, 20, 20, 255), width=1)
    draw.line([px, py - 20, px, py + 20], fill=(230, 20, 20, 255), width=1)
    return image


def make_arrow():
    """256² 위쪽 (+Z) 을 가리키는 흰 화살표, 알파 마스크 (밖은 0)."""
    size = 256
    image = Image.new("RGBA", (size, size), (255, 255, 255, 0))
    draw = ImageDraw.Draw(image)
    draw.polygon([(128, 16), (232, 120), (168, 120), (168, 240), (88, 240), (88, 120), (24, 120)], fill=(250, 250, 250, 255))
    return image.resize((size, size), Image.LANCZOS)


def make_stain(seed=3):
    """256² 흰 얼룩: 반지름이 각도마다 흔들리는 원, 가장자리 부드러운 알파. 색은 데칼 color 로 입힘."""
    size = 256
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:size, 0:size]
    u, v = (x + 0.5) / size * 2 - 1, (y + 0.5) / size * 2 - 1
    angle, radius = np.arctan2(v, u), np.hypot(u, v)
    wobble = np.zeros_like(angle)
    for k in range(2, 7):
        wobble += rng.uniform(0.02, 0.07) * np.sin(k * angle + rng.uniform(0, 2 * np.pi))
    edge = 0.72 + wobble
    alpha = np.clip((edge - radius) / 0.08, 0, 1)
    rgba = np.zeros((size, size, 4), np.uint8)
    rgba[..., :3] = 255
    rgba[..., 3] = (alpha * 255).round().astype(np.uint8)
    return Image.fromarray(rgba, "RGBA")


def make_crack():
    """512² 균열: 기본색 (어두운 선, 알파 = 선) 과 탄젠트 공간 노멀 (선이 파인 홈). 높이 = −선 세기 → 노멀 = 높이의 기울기."""
    size = 512
    rng = np.random.default_rng(7)
    mask = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(mask)

    def branch(x, y, angle, length, width, depth):
        for _ in range(int(length / 8)):
            angle += rng.normal(0, 0.35)
            nx, ny = x + 8 * math.cos(angle), y + 8 * math.sin(angle)
            draw.line([x, y, nx, ny], fill=255, width=max(1, int(width)))
            x, y = nx, ny
            width = max(1.0, width * 0.97)
            if depth < 3 and rng.random() < 0.08:
                branch(x, y, angle + rng.choice([-1, 1]) * rng.uniform(0.6, 1.1), length * 0.5, width * 0.7, depth + 1)

    for a in (0.0, 2.1, 4.2):
        branch(256, 256, a + rng.uniform(-0.3, 0.3), 220, 6, 0)
    line = np.asarray(mask, np.float32) / 255.0
    # 부드러운 홈 (상자 블러 두 번)
    soft = line.copy()
    for _ in range(2):
        soft = (np.roll(soft, 1, 0) + np.roll(soft, -1, 0) + np.roll(soft, 1, 1) + np.roll(soft, -1, 1) + soft) / 5.0
    edge_fade = np.clip((0.95 - np.hypot(*(np.mgrid[0:size, 0:size] / size * 2 - 1))) / 0.15, 0, 1)
    alpha = np.clip(soft * 1.6, 0, 1) * edge_fade
    base = np.zeros((size, size, 4), np.uint8)
    base[..., :3] = 40
    base[..., 3] = (alpha * 255).round().astype(np.uint8)
    height = -soft * edge_fade
    # 노멀 맵 규칙 (MaterialSurface.hlsli, Mesh::CreatePlane): 탄젠트 x = +u (오른쪽), y = B = +v (이미지 아래쪽, 행 번호가 커지는 쪽)
    dhdx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5 * 6.0
    dhdv = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5 * 6.0
    n = np.stack([-dhdx, -dhdv, np.ones_like(height)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    normal = np.zeros((size, size, 4), np.uint8)
    normal[..., :3] = ((n * 0.5 + 0.5) * 255).round().astype(np.uint8)
    normal[..., 3] = 255
    return Image.fromarray(base, "RGBA"), Image.fromarray(normal, "RGBA")


def make_bullet_hole():
    """128² 총자국: 가운데 검은 구멍 + 그을린 고리 (기본색, 알파 = 둥근 마스크) 와 파인 구덩이 노멀 (높이 = −구덩이)."""
    size = 128
    y, x = np.mgrid[0:size, 0:size]
    u, v = (x + 0.5) / size * 2 - 1, (y + 0.5) / size * 2 - 1
    r = np.hypot(u, v)
    angle = np.arctan2(v, u)
    jag = 1.0 + 0.08 * np.sin(7 * angle) + 0.05 * np.sin(13 * angle + 1.0)   # 가장자리를 조금 들쭉날쭉하게 (고정 무늬)
    rr = r / jag
    hole = np.clip((0.22 - rr) / 0.04, 0, 1)
    ring = np.clip((0.75 - rr) / 0.25, 0, 1)
    alpha = np.clip(ring * 0.85 + hole, 0, 1)
    shade = 0.35 * (1 - hole) * (0.6 + 0.4 * rr) + 0.02 * hole
    base = np.zeros((size, size, 4), np.uint8)
    base[..., :3] = (np.clip(shade, 0, 1) * 255).round().astype(np.uint8)[..., None]
    base[..., 3] = (alpha * 255).round().astype(np.uint8)
    # 높이: 구멍 쪽으로 파인 사발 + 가장자리의 살짝 솟은 테
    height = -np.clip(1 - rr / 0.5, 0, 1) ** 2 + 0.25 * np.exp(-((rr - 0.55) / 0.08) ** 2)
    height *= np.clip((0.95 - r) / 0.1, 0, 1)
    # 노멀 맵 규칙: 탄젠트 x = +u (오른쪽), y = +v (이미지 아래쪽)
    dhdx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) * 0.5 * 12.0
    dhdv = (np.roll(height, -1, 0) - np.roll(height, 1, 0)) * 0.5 * 12.0
    n = np.stack([-dhdx, -dhdv, np.ones_like(height)], -1)
    n /= np.linalg.norm(n, axis=-1, keepdims=True)
    normal = np.zeros((size, size, 4), np.uint8)
    normal[..., :3] = ((n * 0.5 + 0.5) * 255).round().astype(np.uint8)
    normal[..., 3] = 255
    return Image.fromarray(base, "RGBA"), Image.fromarray(normal, "RGBA")


def write_textures():
    os.makedirs(TEXTURES, exist_ok=True)
    make_grid().save(os.path.join(TEXTURES, "DecalGrid.png"))
    make_arrow().save(os.path.join(TEXTURES, "DecalArrow.png"))
    make_stain().save(os.path.join(TEXTURES, "DecalStain.png"))
    crack, crack_normal = make_crack()
    crack.save(os.path.join(TEXTURES, "DecalCrack.png"))
    crack_normal.save(os.path.join(TEXTURES, "DecalCrackNormal.png"))
    hole, hole_normal = make_bullet_hole()
    hole.save(os.path.join(TEXTURES, "DecalBulletHole.png"))
    hole_normal.save(os.path.join(TEXTURES, "DecalBulletHoleNormal.png"))
    print("wrote textures in", TEXTURES)


# ---- 씬 ----

def decal_component(base_color="", normal="", size=(1.0, 0.5, 1.0), color=(1.0, 1.0, 1.0, 1.0), metallic=0.0, roughness=0.5,
                    sort_order=0, **extra):
    c = {"type": "Decal", "enabled": True, "baseColorTexture": base_color, "normalTexture": normal, "metallicRoughnessTexture": "",
         "size": list(size), "color": list(color), "metallic": metallic, "roughness": roughness, "normalStrength": 1.0,
         "affectColor": True, "affectNormal": True, "affectRoughness": True, "angleFadeStart": 60.0, "angleFadeEnd": 80.0,
         "edgeFade": 0.1, "uvTiling": [1.0, 1.0], "uvOffset": [0.0, 0.0], "sortOrder": sort_order}
    c.update(extra)
    return c


def decal_object(scene, name, position, rotation=(0.0, 0.0, 0.0), **component):
    objects = scene["objects"]
    obj = {"components": [decal_component(**component)], "id": max((o["id"] for o in objects), default=0) + 1, "material": -1, "mesh": -1,
           "name": name, "position": list(position), "rotation": list(rotation), "scale": [1.0, 1.0, 1.0]}
    objects.append(obj)
    return obj


def main():
    write_textures()
    base = load("CharacterMaterials.json")
    scene = {k: base[k] for k in ("version", "ambientColor", "clearColor")}
    template = dict(base["materials"][0])
    materials = []
    meshes = [{"a": 1, "b": 1, "color": [1, 1, 1, 1], "params": [20.0, 20.0, 0.0, 0.0], "type": "plane"},   # 0 바닥 20 m
              {"a": 64, "b": 32, "color": [1, 1, 1, 1], "params": [0.7, 0.0, 0.0, 0.0], "type": "sphere"},  # 1 구 (반지름 0.7)
              {"a": 0, "b": 0, "color": [1, 1, 1, 1], "params": [1.0, 0.0, 0.0, 0.0], "type": "cube"}]      # 2 상자 (한 변 1)

    def material(name, color, emissive=(0.0, 0.0, 0.0), roughness=0.8, metallic=0.0):
        materials.append(dict(template, name=name, baseColor=list(color) + [1.0], emissive=list(emissive), roughness=roughness, metallic=metallic))
        return len(materials) - 1

    floor_material = material("Decal/Floor", (0.5, 0.5, 0.52), roughness=0.8)
    wall_material = material("Decal/Wall", (0.55, 0.53, 0.5), roughness=0.9)
    pin_material = material("Decal/Pin", (0.1, 0.02, 0.02), emissive=(3.0, 0.2, 0.2))
    gold_material = material("Decal/Gold", (1.0, 0.78, 0.34), roughness=0.3, metallic=1.0)
    sphere_material = material("Decal/Sphere", (0.45, 0.47, 0.5), roughness=0.5)
    pillar_material = material("Decal/Pillar", (0.4, 0.42, 0.45), roughness=0.7)

    objects = []
    scene["objects"] = objects

    def add(name, mesh, mat, position, scale, rotation=(0.0, 0.0, 0.0)):
        objects.append({"id": len(objects) + 1, "material": mat, "mesh": mesh, "name": name, "position": list(position),
                        "rotation": list(rotation), "scale": list(scale)})

    add("Floor", 0, floor_material, (0.0, 0.0, 0.0), (1.0, 1.0, 1.0))
    # A: 핀 (계획 3.1 의 점 P). 높이 0.8 m — 꼭대기는 상자 (y ≤ 0.5) 밖, 옆면은 각도 페이드로 데칼이 사라짐
    add("PinP", 2, pin_material, (P_POINT[0], 0.4, P_POINT[1]), (0.03, 0.8, 0.03))
    # B: ㄱ자 벽 (안쪽 면 x = −5.85, z = 4.2)
    add("WallB1", 2, wall_material, (-6.0, 1.0, 3.0), (0.3, 2.0, 3.0))
    add("WallB2", 2, wall_material, (-4.75, 1.0, 4.35), (2.2, 2.0, 0.3))
    # C: 금 판
    add("GoldPlate", 2, gold_material, (2.0, 0.05, -2.0), (2.0, 0.1, 2.0))
    # D: 구
    add("Sphere", 1, sphere_material, (-2.0, 0.7, -2.0), (1.0, 1.0, 1.0))
    # E: 기둥 (카메라와 Celeste 사이 — 캐릭터 일부를 가림)
    add("PillarE", 2, pillar_material, (-1.5, 1.0, 6.2), (0.3, 2.0, 0.3))
    # F: 벽 (앞면 z = 8.85)
    add("WallF", 2, wall_material, (2.0, 1.5, 9.0), (4.0, 3.0, 0.3))
    # G: 런타임 데칼 풀 벽 (앞면 z = 8.85). 바닥 줄은 그 앞 z = 7.6
    add("WallG", 2, wall_material, (6.5, 1.5, 9.0), (4.0, 3.0, 0.3))

    # E: Celeste (CharacterMaterials.json 의 캐릭터 설정, 애니메이션 없음). 재질·메시는 이 맵의 표 끝에 붙임
    celeste = dict(next(o for o in base["objects"] if o["name"] == "Celeste"))
    mesh_map, material_map = {}, {}

    def remap(table, src, index, target):
        if index < 0:
            return index
        if index not in table:
            target.append(src[index])
            table[index] = len(target) - 1
        return table[index]

    celeste["mesh"] = remap(mesh_map, base["meshes"], celeste["mesh"], meshes)
    celeste["material"] = remap(material_map, base["materials"], celeste["material"], materials)
    celeste["slotMaterials"] = [remap(material_map, base["materials"], m, materials) for m in celeste.get("slotMaterials", [])]
    celeste["position"] = [-2.0, celeste["position"][1], 7.0]
    celeste["rotation"] = [0.0, 0.0, 0.0]   # 바인드 자세에서 −Z (카메라 쪽) 를 봄
    celeste["id"] = len(objects) + 1
    objects.append(celeste)

    scene["materials"] = materials
    scene["meshes"] = meshes

    # 데칼
    decal_object(scene, "DecalA_Grid", (2.0, 0.0, 3.0), base_color=GRID, size=(2.0, 1.0, 2.0))
    decal_object(scene, "DecalA_Red", (5.0, 0.0, 3.0), base_color=STAIN, size=(1.5, 1.0, 1.5), color=(0.8, 0.1, 0.08, 1.0), sort_order=0)
    decal_object(scene, "DecalA_Blue", (5.5, 0.0, 3.4), base_color=STAIN, size=(1.5, 1.0, 1.5), color=(0.1, 0.2, 0.8, 1.0), sort_order=1)
    decal_object(scene, "DecalB_Arrow", (-5.4, 0.0, 3.4), base_color=ARROW, size=(2.0, 1.0, 2.0), color=(0.9, 0.8, 0.1, 1.0))
    decal_object(scene, "DecalC_PaintGold", (2.0, 0.1, -2.0), base_color=STAIN, size=(1.4, 0.6, 1.4), color=(0.9, 0.9, 0.9, 1.0))
    decal_object(scene, "DecalC_PaintFloor", (4.5, 0.0, -2.0), base_color=STAIN, size=(1.4, 0.6, 1.4), color=(0.9, 0.9, 0.9, 1.0))
    decal_object(scene, "DecalD_Sphere", (-2.0, 1.0, -2.0), base_color=GRID, size=(1.2, 1.0, 1.2))
    decal_object(scene, "DecalE_Floor", (-2.0, 0.0, 7.0), base_color=STAIN, size=(2.5, 3.0, 2.5), color=(0.15, 0.5, 0.15, 1.0))
    # 기둥 앞면 (z = 6.05): X 축으로 −90° 돌려 −Y 가 +Z (기둥 쪽) 를 향함
    decal_object(scene, "DecalE_Pillar", (-1.5, 1.1, 6.05), rotation=(-math.pi / 2, 0.0, 0.0), base_color=ARROW, size=(0.5, 0.3, 0.6),
                 color=(0.9, 0.2, 0.6, 1.0))
    decal_object(scene, "DecalF_Crack", (2.0, 1.3, 8.85), rotation=(-math.pi / 2, 0.0, 0.0), base_color=CRACK, normal=CRACK_NORMAL,
                 size=(2.0, 0.4, 2.0), roughness=0.9)

    # G: 런타임 데칼 풀 (계획 6단계). 같은 오브젝트의 DecalSpawnTest 가 재생 중 24발을 찍음 — capacity 20 이라 처음 4발은 덮어씀.
    # 수명 3 초 (끝 1 초 페이드). 편집 모드에서는 자국이 없음.
    pool = decal_component(base_color=HOLE, normal=HOLE_NORMAL, size=(0.2, 0.1, 0.2), roughness=0.7)
    pool.update({"type": "DecalPool", "capacity": 20, "lifetime": 3.0, "fadeTime": 1.0})
    objects.append({"components": [pool, {"type": "DecalSpawnTest", "enabled": True, "everyFrames": 2}],
                    "id": max(o["id"] for o in objects) + 1, "material": -1, "mesh": -1, "name": "PoolG_BulletHoles",
                    "position": [6.5, 0.5, 7.0], "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0]})

    env = dict(base["environment"])
    post = dict(env.get("postProcess", {}))
    post.update({"bloomEnabled": False, "blurEnabled": False, "motionBlurEnabled": False, "ssrEnabled": False, "dofEnabled": False})
    env["postProcess"] = post
    shadow = dict(env.get("shadow", {}))
    shadow["distance"] = 30.0
    env["shadow"] = shadow
    scene["environment"] = env
    scene["lights"] = [dict(base["lights"][0], direction=[-0.4, -0.75, 0.5], intensity=1.5)]

    eye, target = (0.0, 7.0, -8.0), (0.0, 0.0, 3.0)
    yaw, pitch = look(eye, target)
    scene["camera"] = dict(base["camera"], position=list(eye), yaw=yaw, pitch=pitch)
    save("Decal.json", scene)


def add_puddle_decal():
    """PuddleWater.json 맨 뒤에 웅덩이 경계에 걸친 격자 데칼 하나 (젖음 확인: 비가 오면 데칼도 어두워지고 웅덩이 안은 매끈함)."""
    current = load("PuddleWater.json")
    if any(o["name"] == "Decal" for o in current["objects"]):
        print("PuddleWater.json already has Decal")
        return
    decal_object(current, "Decal", (0.5, 0.0, 1.5), base_color=GRID, size=(2.0, 1.0, 2.0))
    save("PuddleWater.json", current)


if __name__ == "__main__":
    import sys
    if "--add-decal" in sys.argv:
        add_puddle_decal()
    else:
        main()
