# 낙뢰 테스트 씬 생성 (docs/features/lightning/lightning-plan.html). 기존 씬은 고치지 않음.
#
#   Lightning.json      밤 장면: 하늘 큐브 없음(어두운 배경색), IBL 약하게, 달빛(약한 방향광), 넓은 어두운 바닥, 기둥 몇 개.
#                       가까운 번개 BoltNear (카메라 앞 약 37 m, 높이 120 m — 위쪽은 화면 밖) 와 먼 번개 BoltFar (약 330 m, 높이 220 m).
#                       firstDelay 를 고정해 결정적 실행에서 첫 낙뢰 프레임이 정해짐: BoltNear 0.5 초, BoltFar 1.5 초.
#                       (--particle-step=0.0166667 이면 BoltNear 는 프레임 35 쯤 선도·36 에 첫 뇌격, BoltFar 는 95 쯤 선도·96 부터 뇌격)
#                       TAA·블룸 켬 (TAA 뒤에 그리는지 확인용). 자동 낙뢰 간격은 길게 (검증 창 안에서 한 번만).
#   LightningRain.json  같은 장면 + 비 (번쩍임 때 빗줄기도 밝아지는지).
#   LightningSky.json   같은 장면 + TaaEdges.json 의 HDR 하늘 큐브를 노출 0.1 로 어둡게 (하늘 배율이 하늘을 밝히는지).
#   LightningSpread.json 같은 장면, BoltNear 만 targetSpread 15 m · 자동 간격 1.2~1.5 초 (낙뢰마다 낙하 지점이 바뀌는지). BoltFar 는 뺌.
#
# 검증 실행 예 (편집 모드에서도 번개가 돎 — 재생 필요 없음):
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=Lightning.json --particle-step=0.0166667
#                      --exit-after=36 --screenshot=<png>        (--lightning=0 이면 번개 없음, --lightning-flash=0 이면 띠만)
# 실행: python make_lightning_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀)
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


def bolt(first_delay, seed, height, spread, intensity=12.0, width=0.8, target_spread=0.0, interval=(30.0, 40.0)):
    # 기본값은 Scene/Lightning.h 와 같음 (씬 파일에 다 적어 두어 기본값이 바뀌어도 이 씬은 그대로). 간격만 길게.
    return {"type": "Lightning", "enabled": True, "height": height, "startSpread": spread, "targetSpread": target_spread, "generations": 7, "jaggedness": 0.18,
            "branchChance": 0.3, "branchLength": 0.35, "branchBrightness": 0.35, "width": width, "coreWidth": 0.25,
            "minPixelWidth": 1.5, "color": [0.75, 0.85, 1.0], "intensity": intensity, "softness": 0.5, "autoStrike": True,
            "intervalMin": interval[0], "intervalMax": interval[1], "firstDelay": first_delay, "strikeSerial": 0, "seed": seed,
            "leaderTime": 0.06, "leaderBrightness": 0.1, "strokes": 3, "strokeGap": 0.07, "strokeHold": 0.034,
            "strokeDecay": 0.025, "afterglow": 0.25, "afterglowLevel": 0.12, "lightCount": 2, "lightIntensity": 60.0, "lightRange": 80.0,
            "flashAmbient": 1.5, "flashSky": 1.5, "flashRange": 600.0}


def main():
    base = load("ParticleAll.json")
    taa = load("TaaEdges.json")
    rain_scene = load("Rain.json")
    scene = dict(base)

    floor_mesh = dict(next(m for m in base["meshes"] if m.get("type") == "plane"))
    floor_material = dict(next(m for m in base["materials"] if m["name"] == "Floor"))
    ground = dict(floor_material, name="Lightning/Ground", albedoTexture="", baseColor=[0.18, 0.19, 0.2, 1.0], metallic=0.0, roughness=0.85)
    stone = dict(floor_material, name="Lightning/Stone", albedoTexture="", baseColor=[0.55, 0.55, 0.58, 1.0], metallic=0.0, roughness=0.6)
    scene["materials"] = [ground, stone]
    cube = {"a": 0, "b": 0, "color": [1.0, 1.0, 1.0, 1.0], "params": [1.0, 0.0, 0.0, 0.0], "type": "cube"}
    scene["meshes"] = [floor_mesh, cube]

    camera = next(o for o in base["objects"] if o["name"] == "Main Camera")
    floor = next(o for o in base["objects"] if o["name"] == "Floor")
    floor = dict(floor, mesh=0, material=0, scale=[60.0, 1.0, 60.0])   # 12 m 판 × 60 = 720 m
    objects = [floor, camera]

    def add(name, mesh=-1, material=-1, position=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0), components=None):
        obj = {"id": max(o["id"] for o in objects) + 1, "material": material, "mesh": mesh, "name": name, "position": list(position),
               "rotation": list(rotation), "scale": list(scale)}
        if components:
            obj["components"] = components
        objects.append(obj)

    # 기둥: 가까운 번개 주변 (점광원이 비추는지) + 카메라 근처 (전역 번쩍임)
    for i, (x, z, h) in enumerate([(2.0, 9.0, 4.0), (9.0, 14.0, 6.0), (5.0, 19.0, 3.0), (-4.0, 6.0, 5.0), (-3.0, -12.0, 2.5), (4.0, -14.0, 3.5)]):
        add("Pillar%d" % i, 1, 1, (x, h * 0.5, z), scale=(1.2, h, 1.2))

    add("BoltNear", position=(6.0, 0.0, 12.0), components=[bolt(0.5, 7, 120.0, 30.0)])
    add("BoltFar", position=(-80.0, 0.0, 300.0), components=[bolt(1.5, 3, 220.0, 60.0, intensity=20.0, width=2.0)])
    scene["objects"] = objects

    # 밤: HDR 하늘을 노출로 어둡게, 달빛 하나, 환경광 약하게. TAA·블룸 켬
    env = dict(base["environment"])
    env["skybox"] = ""
    env["exposure"] = 1.0
    env["iblIntensity"] = 0.12
    post = dict(env.get("postProcess", {}))
    post.update({"bloomEnabled": True, "bloomIntensity": 0.6, "bloomThreshold": 1.0, "bloomKnee": 0.5, "taaEnabled": True, "taaFeedback": 0.1})
    env["postProcess"] = post
    shadow = dict(env.get("shadow", {}))
    shadow["distance"] = 40.0
    env["shadow"] = shadow
    scene["environment"] = env
    moon = dict(base["lights"][0], color=[0.55, 0.65, 1.0], intensity=0.15, direction=[0.3, -0.6, 0.75], castShadows=True)
    scene["lights"] = [moon]
    scene["ambientColor"] = [0.02, 0.02, 0.03]
    scene["clearColor"] = [0.005, 0.005, 0.01, 1.0]

    position = [0.0, 1.8, -25.0]
    yaw, pitch = look(position, [0.0, 16.0, 40.0])
    scene["camera"] = dict(base["camera"], position=position, yaw=yaw, pitch=pitch)
    camera["position"] = position
    camera["rotation"] = [pitch, yaw, 0.0]
    save("Lightning.json", scene)

    # 비 추가판
    rain_obj = next(o for o in rain_scene["objects"] if o["name"] == "Rain")
    rainy = dict(scene)
    rainy_objects = list(objects)
    rainy_objects.append(dict(rain_obj, id=max(o["id"] for o in objects) + 1))
    rainy["objects"] = rainy_objects
    save("LightningRain.json", rainy)

    # 하늘 큐브판: 하늘이 보여야 하늘 배율을 확인할 수 있음. 큐브가 밝아 노출로 밤처럼 어둡게 (번개 세기도 같이 줄어듦)
    sky = dict(scene)
    sky_env = dict(env, skybox=taa["environment"]["skybox"], exposure=0.1)
    sky["environment"] = sky_env
    save("LightningSky.json", sky)

    # 낙하 지점 흩뿌리기판: BoltNear 만, targetSpread 15 m, 낙뢰를 자주 (같은 실행에서 여러 낙하 지점을 봄)
    spread_scene = dict(scene)
    spread_objects = [o for o in objects if o["name"] != "BoltFar"]
    spread_objects = [dict(o, components=[bolt(0.5, 7, 120.0, 30.0, target_spread=15.0, interval=(1.2, 1.5))]) if o["name"] == "BoltNear" else o
                      for o in spread_objects]
    spread_scene["objects"] = spread_objects
    save("LightningSpread.json", spread_scene)


if __name__ == "__main__":
    main()
