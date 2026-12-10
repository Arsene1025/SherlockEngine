# 쉬는 이미터 건너뛰기 테스트 맵 생성 (docs/features/vfx-gpu-particles/particle-idle-skip-plan.html 3.1). 기존 씬은 고치지 않음.
#
#   ParticleIdleSkip.json  ParticleAll.json 의 환경·바닥·카메라·조명을 그대로 쓰고 이미터만 새로 둠. 이미터 33개:
#     IdleAlpha0~7    spawnRate 0, 알파. 용량 128 × 3 · 256 × 5 (DockToCarrier 의 알파 풀과 같은 구성) — 정렬 비용
#     IdleAdd0~19     spawnRate 0, 가산. 용량 8~1024 섞음 — 시뮬레이션 비용
#     PulseSparks     spawnRate 0 + PulseEmitter (재생 모드에서만 1 초마다 0.08 초 뿜음 — 게임의 버스트 풀과 비슷한 깨어남)
#     SmokeAlpha      알파 연기, spawnRate 40 — 늘 활성
#     SparksAdd       가산 불꽃, spawnRate 200 — 늘 활성
#     BlinkAlpha      알파, spawnRate 1 · 수명 0.4 초 — 약 1 초마다 입자 하나가 0.4 초 보였다가 쉼 (깨어나는 경로)
#     BlinkAdd        가산, 같은 설정
#   깜빡이는 이미터는 셰이더 페이드(1 − t)가 고정이라 intensity 를 크게, endSize = startSize 로 두어 죽기 직전까지 보이게 함.
#
# 검증 실행 예 (편집 모드에서 파티클이 돎 — 재생 필요 없음, PulseSparks 는 편집 모드에서 쉼):
#   SherlockEditor.exe --project=<SherlockTestScenes.sherlock> --scene=ParticleIdleSkip.json --particle-step=0.016
#                      --exit-after=N --screenshot=<png> [--particle-idle-skip=0]
#   로그의 "자동 검증: 파티클 emitters=… idle=…" 줄이 그 프레임에 건너뛴 이미터 수.
# 실행: python make_particle_idle_test_scene.py  (이 파일 기준으로 ../../Assets/Scenes 에 씀)
import copy
import json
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


def emitter(**kw):
    e = {
        "type": "ParticleEmitter", "enabled": True, "blendMode": 0, "bounce": 0.5, "collide": False,
        "color": [1.0, 1.0, 1.0], "drag": 0.0, "emitRadius": 0.1, "endSize": 0.1, "endTint": [1.0, 1.0, 1.0],
        "gravity": [0.0, 0.0, 0.0], "intensity": 1.0, "lifetime": 1.0, "maxParticles": 256, "opacity": 1.0,
        "softness": 0.0, "spawnRate": 0.0, "speedVariation": 0.3, "spreadAngle": 30.0, "startSize": 0.1,
        "startSpeed": 1.0, "wind": [0.0, 0.0, 0.0],
    }
    e.update(kw)
    return e


def obj(oid, name, pos, comps):
    return {"id": oid, "name": name, "material": -1, "mesh": -1, "position": list(pos),
            "rotation": [0.0, 0.0, 0.0], "scale": [1.0, 1.0, 1.0], "components": comps}


def main():
    base = load("ParticleAll.json")
    scene = copy.deepcopy(base)
    keep = [o for o in base["objects"] if o["name"] in ("Floor", "Main Camera")]
    objects = keep[:]
    oid = max(o["id"] for o in keep) + 1

    # 쉬는 알파 풀 (뒤쪽 줄, 화면 밖으로 나가도 상관없음 — 입자가 없음)
    for i, cap in enumerate([128, 128, 128, 256, 256, 256, 256, 256]):
        objects.append(obj(oid, f"IdleAlpha{i}", (-3.5 + i, 0.5, 4.0),
                           [emitter(blendMode=1, maxParticles=cap, lifetime=0.9, startSize=0.3, endSize=0.6, color=[0.8, 0.8, 0.85], opacity=0.8)]))
        oid += 1
    # 쉬는 가산 풀
    caps = [8, 8, 16, 16, 64, 64, 256, 256, 384, 384, 384, 384, 384, 512, 512, 1024, 1024, 1024, 1024, 128]
    for i, cap in enumerate(caps):
        objects.append(obj(oid, f"IdleAdd{i}", (-4.75 + i * 0.5, 0.2, 5.5),
                           [emitter(maxParticles=cap, lifetime=0.5, startSize=0.05, endSize=0.02, intensity=4.0, color=[1.0, 0.7, 0.3])]))
        oid += 1
    # 재생 모드 버스트
    objects.append(obj(oid, "PulseSparks", (2.8, 0.3, 1.5),
                       [emitter(maxParticles=512, lifetime=0.6, startSpeed=5.0, spreadAngle=40.0, gravity=[0.0, -9.8, 0.0],
                                startSize=0.03, endSize=0.01, intensity=4.0, color=[1.0, 0.75, 0.35]),
                        {"type": "PulseEmitter", "enabled": True, "interval": 1.0, "burstSeconds": 0.08, "burstRate": 2500.0}]))
    oid += 1
    # 늘 활성
    objects.append(obj(oid, "SmokeAlpha", (-1.8, 0.05, 0.8),
                       [emitter(blendMode=1, maxParticles=1024, spawnRate=40.0, lifetime=2.0, startSpeed=0.4, spreadAngle=25.0,
                                gravity=[0.0, 0.3, 0.0], startSize=0.25, endSize=0.7, color=[1.0, 0.9, 0.75], intensity=1.5, opacity=0.8,
                                endTint=[0.15, 0.15, 0.18])]))
    oid += 1
    objects.append(obj(oid, "SparksAdd", (1.8, 0.4, 0.8),
                       [emitter(maxParticles=1024, spawnRate=200.0, lifetime=1.0, startSpeed=2.0, spreadAngle=180.0, gravity=[0.0, -6.0, 0.0],
                                startSize=0.04, endSize=0.01, intensity=6.0, color=[1.0, 0.6, 0.2])]))
    oid += 1
    # 깜빡임: 약 1 초마다 입자 하나, 수명 0.4 초
    objects.append(obj(oid, "BlinkAlpha", (-0.5, 1.2, 0.0),
                       [emitter(blendMode=1, maxParticles=128, spawnRate=1.0, lifetime=0.4, startSpeed=0.0, emitRadius=0.0,
                                startSize=0.7, endSize=0.7, color=[0.3, 0.9, 1.0], intensity=6.0, opacity=1.0)]))
    oid += 1
    objects.append(obj(oid, "BlinkAdd", (0.6, 1.2, 0.0),
                       [emitter(maxParticles=64, spawnRate=1.0, lifetime=0.4, startSpeed=0.0, emitRadius=0.0,
                                startSize=0.7, endSize=0.7, color=[1.0, 0.3, 0.8], intensity=8.0)]))
    oid += 1

    scene["objects"] = objects
    save("ParticleIdleSkip.json", scene)


if __name__ == "__main__":
    main()
