# 인스턴싱 테스트 씬 생성 (docs/features/rhi-features/rhi-features-plan.html 3단계, docs/study/instancing-study.html).
#
#   Instancing.json   DeferredMaterials.json 의 재질·방향광을 가져와 64 x 64 = 4096 개 격자를 만듦.
#     열 16 개씩 네 줄무늬 = 재질 넷 → 인스턴스 패스 넷을 모두 지나감
#       D_Dielectric, D_Metal   G-buffer 인스턴스 (디퍼드 불투명)
#       F_ClearcoatNormal       메인(포워드) 인스턴스 — 디퍼드 프레임에서도 포워드로 빠지는 불투명 재질
#       D_Cutout                알파 테스트 그림자 인스턴스 (alphaCutoff > 0)
#     행 홀짝 = 메시 둘 (상자, 낮은 구) → 재질 x 메시 = 배치 여덟 (뷰마다 컬링 뒤 연속 구간)
#     배치에서 빠져야 하는 것 (같은 메시·재질 사이에 섞음): Highlight, Dissolve, F_Blend(블렌딩) — 그 자리에서 배치가 끊기지 않고
#       나머지끼리 묶이는지 (정렬 키가 같은 것끼리 붙어 있음)
#     음수 스케일(미러) 네 개씩 이웃: 배치에서 빠지지는 않고 다른 PSO(감기 순서)의 인스턴스 배치가 됨
#   InstancingRain.json  위 씬 + Rain 오브젝트 — 비 차폐 맵(바이어스 없는 그림자 PSO 의 인스턴스 변형)도 배치로 그리는지 확인 (--rain-time=3)
#   InstancingPreview.json  위 씬 + 카메라 오브젝트 하나 (격자 안쪽을 비스듬히 봄) — 4단계 GPU 컬링은 메인 뷰만, 카메라 미리보기(뷰 1)는
#     3단계 CPU 경로. 한 프레임에 두 경로가 같이 돌 때 확인 (--select="Preview Camera" --gpu-culling=1)
#
#     배치 안에서 움직이는 것: Rotator 둘 (G-buffer 줄무늬·포워드 줄무늬에 하나씩, --play=1 --debug-view=16 으로 속도 버퍼 확인)
#
# 실행: python make_instancing_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀. 기존 씬은 고치지 않음)
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
SCENES = os.path.normpath(os.path.join(HERE, "..", "..", "Assets", "Scenes"))

GRID = 64
SPACING = 1.0
STRIPES = ["D_Dielectric", "D_Metal", "F_ClearcoatNormal", "D_Cutout"]


def load(name):
    with open(os.path.join(SCENES, name), encoding="utf-8-sig") as f:
        return json.load(f)


def save(name, scene):
    text = json.dumps(scene, indent=2, ensure_ascii=False)
    with open(os.path.join(SCENES, name), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(text + "\n")
    print("wrote", name, len(scene["objects"]), "objects")


def material_index(scene, name):
    found = [i for i, m in enumerate(scene["materials"]) if m["name"] == name]
    assert len(found) == 1, name
    return found[0]


def make():
    base = load("DeferredMaterials.json")
    scene = {k: v for k, v in base.items() if k != "objects"}
    # 방향광 하나 (그림자: 캐스케이드). 지역광은 뷰가 늘어 비교가 길어지므로 뺌.
    scene["lights"] = [l for l in base["lights"] if l["type"] == 0][:1]
    scene["environment"]["shadow"]["distance"] = 60.0
    scene["environment"]["ssao"]["enabled"] = False
    scene["camera"] = {"pitch": 0.55, "position": [0.0, 16.0, -40.0], "yaw": 0.0}
    scene["meshes"] = [
        {"a": 21, "b": 21, "color": [1, 1, 1, 1], "params": [90.0, 90.0, 0.0, 0.0], "type": "plane"},   # 0 바닥
        {"a": 0, "b": 0, "color": [1, 1, 1, 1], "params": [1.0, 0.0, 0.0, 0.0], "type": "cube"},         # 1 상자
        {"a": 16, "b": 8, "color": [1, 1, 1, 1], "params": [0.35, 0.0, 0.0, 0.0], "type": "sphere"},     # 2 낮은 구
    ]
    stripes = [material_index(scene, n) for n in STRIPES]
    floor_material = material_index(scene, "BumpFloor")
    blend_material = material_index(scene, "F_Blend")

    objects = [{"id": 1, "material": floor_material, "mesh": 0, "name": "Floor", "position": [0.0, 0.0, 0.0],
                "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0]}]
    next_id = 2
    half = (GRID - 1) * SPACING * 0.5
    for row in range(GRID):
        for col in range(GRID):
            mesh = 1 if row % 2 == 0 else 2
            obj = {
                "id": next_id, "material": stripes[col // (GRID // len(STRIPES))], "mesh": mesh,
                "name": f"I_{row}_{col}",
                "position": [col * SPACING - half, 0.25 if mesh == 1 else 0.35, row * SPACING - half],
                "rotation": [0.0, (row * 7 + col * 13) % 10 * 0.15, 0.0],
                "scale": [0.45, 0.45, 0.45] if mesh == 1 else [1.0, 1.0, 1.0],
            }
            # 배치에서 빠지는 오브젝트와 미러 묶음 (화면 아래쪽에 보이는 6~8 행 가운데 열, 뒤쪽 컷아웃 줄무늬)
            key = (row, col)
            if key in [(6, 22), (7, 36), (12, 52)]:
                obj["components"] = [{"type": "Highlight", "enabled": True, "tintColor": [1.0, 0.05, 0.05, 1.0], "tintAmount": 0.7,
                                      "flashColor": [1.0, 1.0, 1.0, 1.0], "flashIntensity": 0.0, "rimColor": [1.0, 0.2, 0.1, 1.0],
                                      "rimIntensity": 0.0, "rimPower": 3.0}]
            elif key in [(6, 26), (7, 40), (12, 56)]:
                obj["components"] = [{"type": "Dissolve", "enabled": True, "amount": 0.4, "edgeWidth": 0.05,
                                      "edgeColor": [1.0, 0.45, 0.1, 1.0], "edgeIntensity": 4.0}]
            elif row in (8, 14) and col in (18, 19, 20, 21, 34, 35, 36, 37, 50, 51, 52, 53):
                obj["scale"] = [-obj["scale"][0], obj["scale"][1], obj["scale"][2]]   # 미러: 다른 PSO (감기 순서) — 이웃 넷이 미러 인스턴스 배치가 됨
            elif key in [(6, 33), (7, 30)]:
                obj["material"] = blend_material
            elif key in [(4, 28), (5, 38)]:
                obj["components"] = [{"type": "Rotator", "enabled": True, "degreesPerSecond": [0.0, 180.0, 0.0]}]
            objects.append(obj)
            next_id += 1
    scene["objects"] = objects
    save("Instancing.json", scene)

    rain = dict(scene)
    rain["objects"] = objects + [{
        "components": [{"areaHeight": 12.0, "areaRadius": 15.0, "brightness": 1.0, "color": [0.7, 0.75, 0.8], "dryTime": 60.0,
                        "enabled": True, "fallSpeed": 9.0, "intensity": 1.0, "maxDrops": 20000, "nearFade": 0.5,
                        "occlusionResolution": 1024, "occlusionSize": 80.0, "puddles": 0.5, "ripples": True, "seed": 1,
                        "splashes": False, "streakLength": 0.4, "streakWidth": 0.004, "type": "Rain", "wetTime": 20.0,
                        "wetness": 1.0, "wind": [1.5, 0.0, 0.5]}],
        "id": next_id, "material": -1, "mesh": -1, "name": "Rain", "position": [0.0, 0.0, 0.0],
        "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0]}]
    save("InstancingRain.json", rain)

    preview = dict(scene)
    preview["objects"] = objects + [{
        "components": [{"blendTime": 0.0, "enabled": True, "farZ": 1000.0, "fovY": 45.0, "nearZ": 0.1, "orthoSize": 25.0,
                        "orthographic": False, "priority": 0, "type": "CameraComponent"}],
        "id": next_id, "material": -1, "mesh": -1, "name": "Preview Camera", "position": [-20.0, 4.0, -20.0],
        "rotation": [0.2, 0.785, 0.0], "scale": [1.0, 1.0, 1.0]}]
    save("InstancingPreview.json", preview)


if __name__ == "__main__":
    make()
