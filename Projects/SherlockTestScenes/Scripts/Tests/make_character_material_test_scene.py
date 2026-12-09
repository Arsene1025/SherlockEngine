# 캐릭터 재질 테스트 맵·텍스처·glTF 생성 (docs/features/character-materials/character-materials-plan.html). 기존 씬은 고치지 않음.
#
# Celeste 모델(Assets/Models/Celeste, Nereides-Engine 테스트 모델에서 복사)에는 기본 색·노멀 정도만 있어서,
# 모공 노멀·SSS 마스크·머리카락 방향·눈 높이 같은 텍스처는 직접 만듦 (Assets/Textures/CharacterTest/):
#   PoreNormal.png        디테일 노멀 (모공: 무작위 작은 구멍, 타일링). 탄젠트 공간, +Y = v 증가 (엔진 노멀 맵 규칙)
#   DetailMaskHalf.png    R = u < 0.5 이면 1, 아니면 0 (구의 절반에만 모공)
#   SssMaskStripes.png    R = v 방향 줄무늬 1 / 0 (SSS 세기가 0 인 띠)
#   EyeAlbedo.png         흰자·홍채(파랑 줄무늬)·동공·테두리
#   EyeHeight.png         R = 흰자 1, 홍채·동공 0 (홍채가 안으로 들어감, 기준면 1)
#   HairAlbedo.png        RGBA: 세로 가닥, 아래로 갈수록 가늘어지는 알파 (MASK 가장자리)
#   HairDirection.png     가닥 방향 (RG: 탄젠트 공간, 세로 + 물결)
#   HairTranslucency.png  R = 투과 세기
#   CelesteEyeHeight.png  Celeste 눈 텍스처(T_EYES_BaseColor_ALTERNATIVE_01)의 홍채 자리(중심 (0.502, 0.502), 반지름 0.105)에 맞춘 높이
#
# 씬 (Assets/Scenes/CharacterMaterials.json, 맵 하나):
#   가운데 Celeste (바인드 자세, −Z 를 봄): 얼굴·몸·눈물샘 = 피부 + 모공, 머리카락 = 머리카락, 눈 = 패럴랙스
#   왼쪽 (x = −2.5) 비교용 Celeste: 캐릭터 설정 없음 (들여온 그대로)
#   오른쪽 (x = +6) 시험 물체: 피부 구 셋 (모공 반쪽·SSS 줄무늬·비교용 Default), 그림자 막대, 눈 판 둘 (패럴랙스 있음·없음),
#     머리카락 카드 셋, 뒤 판
#   조명: 방향광 하나 + Celeste 둘·머리카락 카드 뒤에 점광원 하나씩 (서로 닿지 않는 거리)
#   시점: VIEWS (얼굴·비교용 얼굴·뒤통수·피부 구·눈·머리카락 카드·전체). 에디터 카메라는 얼굴, 나머지는 --cam-look
#
# glTF (Assets/Models/CharacterTest/ExtrasQuad.gltf): 판 하나, 재질 셋 — extras.sherlock 을 번호(index)·경로(uri) 두 형식으로 씀.
#   --drop=Models\CharacterTest\ExtrasQuad.gltf;0,1,0 --save=<json> 으로 새로 들여온 재질 값을 확인함.
#
# 실행: python make_character_material_test_scene.py  (이 파일 기준으로 ../../Assets 에 씀)
import base64
import json
import math
import os
import struct

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.normpath(os.path.join(HERE, "..", "..", "Assets"))
SCENES = os.path.join(ASSETS, "Scenes")
TEXTURES = os.path.join(ASSETS, "Textures", "CharacterTest")
MODELS = os.path.join(ASSETS, "Models", "CharacterTest")
TEX = "asset:Textures\\CharacterTest\\"


def load(name):
    with open(os.path.join(SCENES, name), encoding="utf-8-sig") as f:
        return json.load(f)


def save(name, scene):
    text = json.dumps(scene, indent=2, ensure_ascii=False)
    with open(os.path.join(SCENES, name), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(text + "\n")
    print("wrote", name)


def save_png(name, array, mode):
    os.makedirs(TEXTURES, exist_ok=True)
    Image.fromarray(np.clip(array * 255.0 + 0.5, 0, 255).astype(np.uint8), mode).save(os.path.join(TEXTURES, name))
    print("wrote", name)


def encode_normal(n):
    n = n / np.linalg.norm(n, axis=-1, keepdims=True)
    return n * 0.5 + 0.5


# ---- 텍스처 ----
def make_textures():
    rng = np.random.default_rng(1207)

    # 모공: 256² 높이 맵에 작은 가우시안 구멍을 흩뿌림 (경계를 넘으면 반대쪽으로 감아 타일링)
    size = 256
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    height = np.zeros((size, size), np.float32)
    for _ in range(420):
        cx, cy = rng.uniform(0, size, 2)
        radius = rng.uniform(1.2, 2.6)
        dx = (xx - cx + size / 2) % size - size / 2
        dy = (yy - cy + size / 2) % size - size / 2
        height -= np.exp(-(dx * dx + dy * dy) / (2 * radius * radius)) * rng.uniform(0.6, 1.0)
    # 잔주름 (가는 사인)
    height += 0.08 * np.sin(xx / size * 2 * math.pi * 9 + 3 * np.sin(yy / size * 2 * math.pi * 2))
    gx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5
    gy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5
    k = 2.5
    normal = np.stack([-gx * k, -gy * k, np.ones_like(gx)], axis=-1)   # +Y = 행(v) 증가 방향
    save_png("PoreNormal.png", encode_normal(normal), "RGB")

    mask = np.zeros((64, 64), np.float32)
    mask[:, :32] = 1.0
    save_png("DetailMaskHalf.png", mask, "L")

    stripes = np.ones((64, 64), np.float32)
    for row in range(64):
        if (row // 8) % 2 == 1:
            stripes[row, :] = 0.0
    save_png("SssMaskStripes.png", stripes, "L")

    # 눈: 512², 가운데가 홍채
    size = 512
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    u = (xx + 0.5) / size - 0.5
    v = (yy + 0.5) / size - 0.5
    r = np.sqrt(u * u + v * v)
    angle = np.arctan2(v, u)
    sclera = np.stack([np.full_like(r, 0.92), np.full_like(r, 0.9), np.full_like(r, 0.86)], axis=-1)
    streak = 0.55 + 0.45 * np.sin(angle * 37) * np.sin(angle * 11 + r * 40)
    iris = np.stack([0.15 + 0.1 * streak, 0.35 + 0.2 * streak, 0.6 + 0.3 * streak], axis=-1) * (0.6 + 0.4 * np.clip((r - 0.08) / 0.14, 0, 1))[..., None]
    albedo = np.where((r < 0.22)[..., None], iris, sclera)
    albedo = np.where((np.abs(r - 0.22) < 0.012)[..., None], np.array([0.05, 0.06, 0.08]), albedo)   # 테두리
    albedo = np.where((r < 0.08)[..., None], np.array([0.01, 0.01, 0.01]), albedo)                    # 동공
    save_png("EyeAlbedo.png", np.power(albedo, 1 / 2.2), "RGB")
    eye_height = np.clip((r - 0.215) / 0.03, 0.0, 1.0)   # 홍채 0, 흰자 1 (부드러운 경계)
    save_png("EyeHeight.png", eye_height, "L")

    # POM 판 (5단계 3.4): 8 × 8 칸 격자, 칸 윗면 높이 1, 홈 바닥 0 (홈 폭 칸의 18 %, 가장자리 경사 3 %). 알베도는 칸마다 조금 다른 타일 색, 홈은 어두움
    size = 512
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    cell_u = ((xx + 0.5) / size * 8.0) % 1.0
    cell_v = ((yy + 0.5) / size * 8.0) % 1.0
    edge = np.minimum(np.minimum(cell_u, 1.0 - cell_u), np.minimum(cell_v, 1.0 - cell_v))   # 칸 가장자리까지 거리 (칸 단위)
    pom_height = np.clip((edge - 0.09) / 0.03, 0.0, 1.0)
    save_png("PomHeight.png", pom_height, "L")
    cell_id = (np.floor((xx + 0.5) / size * 8.0) + 8.0 * np.floor((yy + 0.5) / size * 8.0)).astype(np.int32)
    tint = 0.85 + 0.15 * np.sin(cell_id * 12.9898)[..., None] * np.array([1.0, 0.8, 0.6])
    tile = np.array([0.75, 0.55, 0.4]) * tint
    groove = np.array([0.08, 0.07, 0.06])
    pom_albedo = groove + (tile - groove) * pom_height[..., None]
    save_png("PomAlbedo.png", np.power(np.clip(pom_albedo, 0.0, 1.0), 1 / 2.2), "RGB")

    # 머리카락: 256 × 512 카드 텍스처. 세로 가닥 (u 위치마다 굵기·밝기 다름), 아래(v→1)로 갈수록 가늘어짐
    w, h = 256, 512
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    vv = (yy + 0.5) / h
    alpha = np.zeros((h, w), np.float32)
    color = np.zeros((h, w, 3), np.float32)
    base = np.array([0.32, 0.19, 0.09], np.float32)
    for _ in range(90):
        x0 = rng.uniform(0, w)
        width = rng.uniform(1.0, 3.5)
        length = rng.uniform(0.65, 1.0)
        wave = rng.uniform(2.0, 6.0)
        phase = rng.uniform(0, 2 * math.pi)
        cx = x0 + wave * np.sin(vv * 2 * math.pi * 1.5 + phase)
        taper = np.clip(1.0 - vv / length, 0.0, 1.0) ** 0.6
        d = np.abs(((xx - cx) + w / 2) % w - w / 2)
        strand = np.clip(1.0 - d / (width * taper + 1e-3), 0.0, 1.0) * (vv < length)
        alpha = np.maximum(alpha, strand)
        color = np.maximum(color, strand[..., None] * base * rng.uniform(0.7, 1.3))
    color = np.where(alpha[..., None] > 0, color / np.maximum(alpha[..., None], 1e-3), base)
    rgba = np.concatenate([np.power(np.clip(color, 0, 1), 1 / 2.2), alpha[..., None]], axis=-1)
    save_png("HairAlbedo.png", rgba, "RGBA")
    # 가닥 방향: v 방향(+Y) + 물결 (가닥 중심선의 기울기와 같은 모양)
    dx = 0.35 * np.cos(vv * 2 * math.pi * 1.5) * np.ones_like(xx)
    direction = np.stack([dx, np.ones_like(dx), np.zeros_like(dx)], axis=-1)
    direction /= np.linalg.norm(direction, axis=-1, keepdims=True)
    save_png("HairDirection.png", direction * 0.5 + 0.5, "RGB")
    translucency = 0.6 + 0.4 * np.clip(vv * 1.5, 0, 1)   # 끝으로 갈수록 얇아 더 비침
    save_png("HairTranslucency.png", translucency, "L")

    # Celeste 눈: 2048² 텍스처의 홍채 자리에 맞춘 높이 (홍채·동공 0, 흰자 1). 크기는 512² 로 충분
    size = 512
    yy, xx = np.mgrid[0:size, 0:size].astype(np.float32)
    r = np.hypot((xx + 0.5) / size - 0.502, (yy + 0.5) / size - 0.502)
    save_png("CelesteEyeHeight.png", np.clip((r - 0.1) / 0.015, 0.0, 1.0), "L")


# ---- glTF: 판 하나, 재질 셋 (extras.sherlock 의 index·uri 두 형식) ----
def make_gltf():
    os.makedirs(MODELS, exist_ok=True)
    positions = [(-0.5, 0.0, -0.5), (0.5, 0.0, -0.5), (0.5, 0.0, 0.5), (-0.5, 0.0, 0.5)]
    normals = [(0.0, 1.0, 0.0)] * 4
    uvs = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
    indices = [0, 2, 1, 0, 3, 2]
    blob = b"".join(struct.pack("<3f", *p) for p in positions) + b"".join(struct.pack("<3f", *n) for n in normals) + \
        b"".join(struct.pack("<2f", *t) for t in uvs) + b"".join(struct.pack("<H", i) for i in indices)
    blob += b"\0" * ((4 - len(blob) % 4) % 4)
    gltf = {
        "asset": {"version": "2.0", "generator": "make_character_material_test_scene.py"},
        "scene": 0, "scenes": [{"nodes": [0, 1, 2]}],
        "nodes": [{"mesh": 0, "name": "Skin"}, {"mesh": 1, "name": "Hair", "translation": [1.2, 0, 0]}, {"mesh": 2, "name": "Eye", "translation": [2.4, 0, 0]}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2}, "indices": 3, "material": m}]} for m in range(3)],
        "buffers": [{"byteLength": len(blob), "uri": "data:application/octet-stream;base64," + base64.b64encode(blob).decode()}],
        "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": 48}, {"buffer": 0, "byteOffset": 48, "byteLength": 48},
                        {"buffer": 0, "byteOffset": 96, "byteLength": 32}, {"buffer": 0, "byteOffset": 128, "byteLength": 12}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [-0.5, 0, -0.5], "max": [0.5, 0, 0.5]},
            {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC2"},
            {"bufferView": 3, "componentType": 5123, "count": 6, "type": "SCALAR"},
        ],
        # 번호 형식은 표준 슬롯처럼 textures[] → images[] (glTF 파일 기준 상대 경로)
        "images": [{"uri": "../../Textures/CharacterTest/PoreNormal.png"}, {"uri": "../../Textures/CharacterTest/DetailMaskHalf.png"},
                   {"uri": "../../Textures/CharacterTest/HairDirection.png"}, {"uri": "../../Textures/CharacterTest/HairAlbedo.png"}],
        "textures": [{"source": 0}, {"source": 1}, {"source": 2}, {"source": 3}],
        "materials": [
            {"name": "Extras_Skin", "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.55, 0.45, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.5},
             "extras": {"sherlock": {"shadingModel": "skin",
                                     "subsurface": {"texture": {"uri": "../../Textures/CharacterTest/SssMaskStripes.png"}, "strength": 0.8},
                                     "detailNormal": {"texture": {"index": 0}, "maskTexture": {"index": 1}, "strength": 1.0, "uvScale": 12.0},
                                     "unknownKey": 1}}},
            {"name": "Extras_Hair", "alphaMode": "MASK", "alphaCutoff": 0.4, "doubleSided": True,
             "pbrMetallicRoughness": {"baseColorTexture": {"index": 3}, "metallicFactor": 0.0, "roughnessFactor": 0.45},
             "extras": {"sherlock": {"shadingModel": "hair",
                                     "hair": {"directionTexture": {"index": 2}, "translucencyTexture": {"uri": "../../Textures/CharacterTest/HairTranslucency.png"},
                                              "shift": [0.08, -0.04], "transmission": 1.5}}}},
            {"name": "Extras_Eye", "pbrMetallicRoughness": {"metallicFactor": 0.0, "roughnessFactor": 0.2},
             "extras": {"sherlock": {"parallax": {"texture": {"uri": "../../Textures/CharacterTest/EyeHeight.png"}, "scale": 0.06, "refPlane": 1.0}}}},
        ],
    }
    with open(os.path.join(MODELS, "ExtrasQuad.gltf"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(gltf, f, indent=1)
    print("wrote ExtrasQuad.gltf")


# ---- 씬 ----
def material(name, **values):
    m = {"albedoSrgb": True, "albedoTexture": "", "alphaCutoff": 0.0, "baseColor": [1.0, 1.0, 1.0, 1.0], "doubleSided": False,
         "emissive": [0.0, 0.0, 0.0], "emissiveTexture": "", "metallic": 0.0, "metallicRoughnessTexture": "", "name": name,
         "normalStrength": 1.0, "normalTexture": "", "occlusionStrength": 1.0, "occlusionTexture": "", "roughness": 0.5, "sampler": 2,
         "unlit": False, "uvScale": [1.0, 1.0], "wireframe": False}
    m.update(values)
    return m


def look(position, target):
    dx, dy, dz = (t - p for t, p in zip(target, position))
    return math.atan2(dx, dz), -math.atan2(dy, math.hypot(dx, dz))


# ---- Celeste: 들여온 재질(Graphics/Import/GltfImporter.cpp ConvertMaterial 과 같은 값) + 캐릭터 설정 ----
CELESTE = os.path.join(ASSETS, "Models", "Celeste", "Celeste.gltf")


def celeste_materials():
    with open(CELESTE, encoding="utf-8") as f:
        root = json.load(f)
    images = root.get("images", [])

    def texture_name(info):
        if not info:
            return ""
        source = root["textures"][info["index"]].get("source")
        image = images[source]
        return "Celeste/%d %s" % (source, image.get("uri", image.get("name", "")))

    result = []
    for index, src in enumerate(root["materials"]):
        pbr = src.get("pbrMetallicRoughness", {})
        normal = src.get("normalTexture")
        occlusion = src.get("occlusionTexture")
        m = material(src.get("name", "Celeste/material%d" % index),
                     baseColor=list(pbr.get("baseColorFactor", [1.0, 1.0, 1.0, 1.0])),
                     metallic=pbr.get("metallicFactor", 1.0) if "pbrMetallicRoughness" in src else 0.0,
                     roughness=pbr.get("roughnessFactor", 1.0),
                     albedoTexture=texture_name(pbr.get("baseColorTexture")),
                     metallicRoughnessTexture=texture_name(pbr.get("metallicRoughnessTexture")),
                     normalTexture=texture_name(normal),
                     normalStrength=normal.get("scale", 1.0) if normal else 1.0,
                     occlusionTexture=texture_name(occlusion),
                     occlusionStrength=occlusion.get("strength", 1.0) if occlusion else 1.0,
                     emissive=list(src.get("emissiveFactor", [0.0, 0.0, 0.0])),
                     emissiveTexture=texture_name(src.get("emissiveTexture")),
                     doubleSided=src.get("doubleSided", False),
                     alphaCutoff=src.get("alphaCutoff", 0.5) if src.get("alphaMode") == "MASK" else 0.0)
        result.append(m)
    result.append(material("Celeste/material%d" % len(root["materials"])))   # 재질 없는 프리미티브용 기본 재질 (임포터가 맨 끝에 둠)
    return result


# 시점 (이름, 눈, 바라보는 점). 씬의 에디터 카메라는 첫 시점 (얼굴). 나머지는 --cam-look=눈x,y,z;점x,y,z 로 봄
# (docs/report/data/2026-12-07-character-materials/cshots.sh). 카메라 오브젝트로 두면 프러스텀 선이 다른 시점에 겹쳐 보여서 두지 않음.
PROPS_X = 6.0      # 시험 물체 묶음을 Celeste 오른쪽으로 옮긴 거리 (뒤 점광원이 서로 닿지 않게)
DEFAULT_X = -2.5   # 비교용 Celeste (캐릭터 설정 없음) 위치
PLATES_X = -5.5    # 피부 투과 판 (두께 3·10·30 mm, 5단계 3.2). 뒤 스폿이 다른 물체에 닿지 않게 비교용 Celeste 왼쪽
POM_X = -9.0       # 바닥에 눕힌 POM 판 둘 (오프셋 한 번 · POM 32 단계, 5단계 3.4)
VIEWS = [
    ("View Face", (0.22, 1.63, -0.5), (0.0, 1.6, 0.0)),                                   # Celeste 얼굴 (기본 시점)
    ("View Face Default", (DEFAULT_X + 0.22, 1.63, -0.5), (DEFAULT_X, 1.6, 0.0)),          # 같은 각도, 들여온 그대로인 Celeste
    ("View Hair Back", (-0.35, 1.7, 0.6), (0.0, 1.55, 0.0)),                              # 뒤통수 (반사 띠·투과)
    ("View Skin Spheres", (PROPS_X - 0.6, 1.2, -1.9), (PROPS_X - 0.6, 0.85, 0.0)),        # 피부 구 (모공·그림자 경계 번짐)
    ("View Eyes", (PROPS_X - 2.6, 2.4, 0.3), (PROPS_X - 1.35, 2.0, 1.6)),                 # 눈 판 둘 (패럴랙스 있음·없음) 비스듬히
    ("View Hair Cards", (PROPS_X + 1.25, 2.0, 0.2), (PROPS_X + 1.25, 2.0, 1.5)),          # 머리카락 카드
    ("View Overview", (2.8, 3.0, -8.5), (2.8, 1.0, 1.0)),                                 # 전체
    # 5단계 (docs/features/character-materials/character-materials-stage5-plan.html)
    ("View Transmission Plates", (PLATES_X, 1.0, -1.1), (PLATES_X, 1.0, 0.0)),            # 두께가 다른 피부 판 셋 + 뒤 스폿 (3.2)
    ("View Hair Marschner", (PROPS_X + 1.95, 2.0, 0.2), (PROPS_X + 1.95, 2.0, 1.5)),      # 왼쪽 Kajiya-Kay 카드, 오른쪽 Marschner 카드 (3.5)
    ("View Parallax Plates", (POM_X, 0.75, -2.6), (POM_X, 0.0, -0.9)),                    # 왼쪽 오프셋 한 번, 오른쪽 POM — 비스듬히 (3.4)
    ("View Hair Scatter", (PROPS_X + 0.4, 2.0, 0.2), (PROPS_X + 0.4, 2.0, 1.5)),          # 가운데 다중 산란 0.4 Marschner 카드, 오른쪽 Kajiya-Kay 카드 (3.5)
]


def make_scene():
    """캐릭터 재질 테스트 맵 하나: 가운데 Celeste (캐릭터 설정), 왼쪽 비교용 Celeste (들여온 그대로), 오른쪽 시험 물체 묶음."""
    base = load("DeferredMaterials.json")
    skin_color = [0.8, 0.55, 0.45, 1.0]
    imported = celeste_materials()
    pores = {"detailNormalTexture": TEX + "PoreNormal.png", "detailNormalStrength": 0.3, "detailUvScale": 40.0}
    character = []
    for m in imported:
        m = dict(m)
        if m["name"] in ("MI_CELESTE_HEAD_01", "MI_CELESTE_BODY_01"):
            m.update(shadingModel="skin", skinTransmission=1.0, **pores)
        elif m["name"] == "MI_CELESTE_CARUNCLE_01":
            m.update(shadingModel="skin", skinTransmission=1.0)
        elif m["name"] == "MI_CELESTE_Hair_06":
            m.update(shadingModel="hair", hairShift=[0.06, -0.06], hairTransmission=1.0)   # 방향 맵 없음 → +V
        elif m["name"].startswith("MI_CELESTE_EYES"):
            m.update(heightTexture=TEX + "CelesteEyeHeight.png", parallaxScale=0.04, parallaxRefPlane=1.0)
        character.append(m)
    # 비교용 Celeste 의 재질은 이름 앞에 "Default/" 를 붙여 구별 (값은 들여온 그대로)
    reference = [dict(m, name="Default/" + m["name"]) for m in imported]

    props = [
        material("Floor", baseColor=[0.5, 0.5, 0.52, 1.0], roughness=0.8),
        material("Skin_Pores", baseColor=skin_color, roughness=0.5, shadingModel="skin",
                 detailNormalTexture=TEX + "PoreNormal.png", detailMaskTexture=TEX + "DetailMaskHalf.png", detailNormalStrength=1.0, detailUvScale=10.0),
        material("Skin_Stripes", baseColor=skin_color, roughness=0.5, shadingModel="skin", subsurfaceTexture=TEX + "SssMaskStripes.png"),
        material("Skin_Reference", baseColor=skin_color, roughness=0.5),   # 셰이딩 모델 Default — SSS 비교용
        material("Blocker", baseColor=[0.2, 0.2, 0.22, 1.0], roughness=0.7),
        material("Eye", albedoTexture=TEX + "EyeAlbedo.png", roughness=0.15, heightTexture=TEX + "EyeHeight.png", parallaxScale=0.06,
                 parallaxRefPlane=1.0, doubleSided=True, sampler=1),
        material("Hair", albedoTexture=TEX + "HairAlbedo.png", roughness=0.45, alphaCutoff=0.4, doubleSided=True, shadingModel="hair",
                 hairDirectionTexture=TEX + "HairDirection.png", subsurfaceTexture=TEX + "HairTranslucency.png", hairShift=[0.08, -0.04],
                 hairTransmission=1.5, sampler=1),
        material("Backdrop", baseColor=[0.25, 0.3, 0.35, 1.0], roughness=0.9),
        material("EyeFlat", albedoTexture=TEX + "EyeAlbedo.png", roughness=0.15, doubleSided=True, sampler=1),   # 패럴랙스 없는 비교용
        material("Skin_Transmission", baseColor=skin_color, roughness=0.5, shadingModel="skin", skinTransmission=1.0),   # 투과 판 (5단계 3.2)
        # POM 판 (5단계 3.4). 기준면 1 = 칸 윗면이 기하 면, 홈이 안으로 들어감. 깊이 parallaxScale 0.08 (판 1 m 에 8 cm)
        material("Pom_Offset", albedoTexture=TEX + "PomAlbedo.png", roughness=0.6, heightTexture=TEX + "PomHeight.png", parallaxScale=0.08,
                 parallaxRefPlane=1.0, sampler=2),
        material("Pom_Occlusion", albedoTexture=TEX + "PomAlbedo.png", roughness=0.6, heightTexture=TEX + "PomHeight.png", parallaxScale=0.08,
                 parallaxRefPlane=1.0, parallaxSteps=32, sampler=2),
        # Marschner 머리카락 카드 (5단계 3.5) — Hair 와 같은 텍스처·값, 반사 모델만 다름
        material("Hair_Marschner", albedoTexture=TEX + "HairAlbedo.png", roughness=0.45, alphaCutoff=0.4, doubleSided=True, shadingModel="hair",
                 hairDirectionTexture=TEX + "HairDirection.png", subsurfaceTexture=TEX + "HairTranslucency.png", hairShift=[0.08, -0.04],
                 hairTransmission=1.5, hairModel="marschner", sampler=1),
        # 다중 산란을 낮춘 Marschner 카드 (hairScatter 0.4). Celeste 머리카락에서 0.3 ~ 0.45 면 평균 밝기가 Kajiya-Kay 와 비슷함
        material("Hair_MarschnerLowScatter", albedoTexture=TEX + "HairAlbedo.png", roughness=0.45, alphaCutoff=0.4, doubleSided=True,
                 shadingModel="hair", hairDirectionTexture=TEX + "HairDirection.png", subsurfaceTexture=TEX + "HairTranslucency.png",
                 hairShift=[0.08, -0.04], hairTransmission=1.5, hairModel="marschner", hairScatter=0.4, sampler=1),
    ]
    first_character = len(props)
    first_reference = first_character + len(character)
    materials = props + character + reference
    meshes = [
        {"a": 21, "b": 21, "color": [1, 1, 1, 1], "params": [24.0, 24.0, 0.0, 0.0], "type": "plane"},
        {"a": 64, "b": 32, "color": [1, 1, 1, 1], "params": [0.7, 0.0, 0.0, 0.0], "type": "sphere"},
        {"a": 0, "b": 0, "color": [1, 1, 1, 1], "params": [1.0, 0.0, 0.0, 0.0], "type": "cube"},
        {"a": 1, "b": 1, "color": [1, 1, 1, 1], "params": [1.0, 1.0, 0.0, 0.0], "type": "plane"},
        {"meshIndex": 0, "path": r"Models\Celeste\Celeste.gltf", "type": "model"},
    ]
    objects = []

    def add(name, mesh, mat, position, rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0), **extra):   # extra: slotMaterials
        objects.append(dict({"id": len(objects) + 1, "material": mat, "mesh": mesh, "name": name, "position": list(position),
                             "rotation": list(rotation), "scale": list(scale)}, **extra))

    face = -math.pi / 2   # 판(+Y 노멀)을 카메라(−Z) 쪽으로 세움
    x = PROPS_X
    add("Floor", 0, 0, (0.0, 0.0, 0.0))
    # Celeste 는 −Z 를 봄. 재질 없는 프리미티브용 기본 재질(임포터가 맨 끝에 둠)을 오브젝트 재질로
    add("Celeste", 4, first_character + len(character) - 1, (0.0, 0.0338591, 0.0),
        slotMaterials=list(range(first_character, first_character + len(character))))
    add("Celeste Default", 4, first_reference + len(reference) - 1, (DEFAULT_X, 0.0338591, 0.0),
        slotMaterials=list(range(first_reference, first_reference + len(reference))))
    add("SkinPores", 1, 1, (x - 2.2, 0.75, 0.0))
    add("SkinStripes", 1, 2, (x, 0.75, 0.0))
    add("SkinReference", 1, 3, (x + 2.2, 0.75, 0.0))
    # 그림자 막대: 방향광과 피부 구 사이 — 구 앞면 높이 0.9 m 쯤에 날카로운 그림자 경계를 만듦 (빛 방향 (−0.6, −0.45, 0.65) 기준)
    add("Blocker", 2, 4, (x + 2.3, 2.6, -3.13), scale=(7.0, 0.08, 0.08))
    add("Eye", 3, 5, (x - 1.9, 2.0, 1.6), rotation=(face, 0.0, 0.0), scale=(0.9, 1.0, 0.9))
    add("EyeFlat", 3, 8, (x - 0.8, 2.0, 1.6), rotation=(face, 0.0, 0.0), scale=(0.9, 1.0, 0.9))
    for i, cx in enumerate((0.9, 1.25, 1.6)):
        add("HairCard%d" % i, 3, 6, (x + cx, 2.0, 1.5 + 0.08 * i), rotation=(face, 0.0, 0.0), scale=(0.5, 1.0, 1.0))
    # Marschner 카드: Kajiya-Kay 카드 셋 오른쪽 (5단계 3.5). 시점 Hair Marschner 에서 오른쪽 Kajiya-Kay 카드와 나란히 보임
    add("HairCardMarschner", 3, 12, (x + 2.3, 2.0, 1.5 + 0.16), rotation=(face, 0.0, 0.0), scale=(0.5, 1.0, 1.0))
    # 다중 산란을 낮춘 Marschner 카드: Kajiya-Kay 카드 셋 왼쪽 빈자리 (오른쪽은 배경판 끝 x + 3 을 넘음). 시점 Hair Scatter
    add("HairCardMarschnerLowScatter", 3, 13, (x + 0.4, 2.0, 1.5 + 0.16), rotation=(face, 0.0, 0.0), scale=(0.5, 1.0, 1.0))
    add("Backdrop", 3, 7, (x, 2.5, 4.5), rotation=(face, 0.0, 0.0), scale=(6.0, 1.0, 5.0))
    # 피부 투과 판 셋 (두께 3·10·30 mm, 0.3 m 정사각형, −Z 를 봄). 뒤 스폿이 판 뒤에서 비춤 — 카메라 쪽 면에 두께에 따른 투과가 보여야 함
    for i, thickness in enumerate((0.003, 0.01, 0.03)):
        add("TransmissionPlate%d" % i, 2, 9, (PLATES_X - 0.4 + 0.4 * i, 1.0, 0.0), scale=(0.3, 0.3, thickness))
    # POM 판 둘 (1 m 평면, 바닥 위 2 mm). 왼쪽 오프셋 한 번, 오른쪽 POM
    add("ParallaxOffsetPlate", 3, 10, (POM_X - 0.6, 0.002, -0.9))
    add("ParallaxOcclusionPlate", 3, 11, (POM_X + 0.6, 0.002, -0.9))

    key = dict(base["lights"][0], direction=[-0.6, -0.45, 0.65], intensity=1.5, color=[1.0, 0.97, 0.92], castShadows=True)
    point = dict(base["lights"][0], type=1, range=2.0, intensity=2.5, color=[1.0, 0.85, 0.7], castShadows=True)
    lights = [key,
              dict(point, position=[0.15, 1.75, 0.45]),                        # Celeste 뒤 (머리카락 투과)
              dict(point, position=[DEFAULT_X + 0.15, 1.75, 0.45]),            # 비교용 Celeste 뒤 (같은 배치)
              dict(point, position=[x + 1.25, 2.1, 2.3], range=4.0, intensity=3.0),   # 머리카락 카드 뒤
              # 투과 판 뒤 스폿 (−Z 쪽을 비춤). 점광원은 그림자 타일 여섯을 써서 아틀라스가 모자라므로 스폿
              dict(point, type=2, position=[PLATES_X, 1.0, 0.8], direction=[0.0, 0.0, -1.0], range=2.0, intensity=4.0,
                   innerConeCos=math.cos(math.radians(30.0)), outerConeCos=math.cos(math.radians(40.0)), color=[1.0, 1.0, 1.0])]
    scene = dict(base)
    scene["materials"] = materials
    scene["meshes"] = meshes
    scene["objects"] = objects
    scene["lights"] = lights
    env = dict(base["environment"])
    post = dict(env.get("postProcess", {}))
    post.update({"taaEnabled": True, "taaFeedback": 0.1})
    env["postProcess"] = post
    scene["environment"] = env
    yaw, pitch = look(VIEWS[0][1], VIEWS[0][2])
    scene["camera"] = dict(base["camera"], position=list(VIEWS[0][1]), yaw=yaw, pitch=pitch)
    save("CharacterMaterials.json", scene)


if __name__ == "__main__":
    make_textures()
    make_gltf()
    make_scene()
