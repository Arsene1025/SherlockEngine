# 6단계 (런타임 데칼 풀) 비용 측정용 임시 씬. Decal.json 에서 데칼·풀·G 벽을 지우고 (costscenes.py 와 같은 바닥) 아래를 만듦:
#   DecalPoolCostTmp_placed.json  배치 데칼 256 개 (costscenes.py 의 rough256 과 같음: 얼룩 1 m, 0.75 m 격자 16×16, 색 + 거칠기)
#   DecalPoolCostTmp_pool.json    같은 모양의 풀 하나 (capacity 256, 수명 없음) + DecalSpawnTest fillGrid=16 — 재생 첫 프레임에 같은 자리 256 발
#   DecalPoolCostTmp_idle.json    같은 풀, 스포너 없음 (살아 있는 칸 0 — 칸 256 개 미리 맞추기만 하는 비용)
# 측정 뒤 지움 (기능 테스트 맵은 Decal.json 하나).
import json, copy, os
P = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../../Projects').replace('\\', '/') + '/SherlockTestScenes/Assets/Scenes/'
s = json.load(open(P + 'Decal.json', encoding='utf-8-sig'))
kind = lambda o: (o.get('components') or [{}])[0].get('type')
tmpl = [o for o in s['objects'] if kind(o) == 'Decal'][0]
base = [o for o in s['objects'] if kind(o) not in ('Decal', 'DecalPool') and o['name'] != 'WallG']
nid = max(o['id'] for o in s['objects']) + 1
look = copy.deepcopy(tmpl['components'][0])
look.update({'size': [1.0, 1.0, 1.0], 'baseColorTexture': 'asset:Textures\\Decal\\DecalStain.png', 'normalTexture': '', 'affectNormal': False, 'affectRoughness': True})

def write(name, objs):
    t = copy.deepcopy(s); t['objects'] = objs
    json.dump(t, open(P + name, 'w', encoding='utf-8'), indent=1)

objs = copy.deepcopy(base); k = nid
for r in range(16):
    for c in range(16):
        o = copy.deepcopy(tmpl); o['id'] = k; k += 1; o['name'] = f'CostDecal{r}_{c}'
        o['position'] = [(c - 7.5) * 0.75, 0.0, 3 + (r - 7.5) * 0.75]; o['rotation'] = [0.0, 0.0, 0.0]
        o['components'] = [copy.deepcopy(look)]
        objs.append(o)
write('DecalPoolCostTmp_placed.json', objs)

for name, spawner in (('pool', True), ('idle', False)):
    pool = copy.deepcopy(look); pool.update({'type': 'DecalPool', 'capacity': 256, 'lifetime': 0.0, 'fadeTime': 1.0})
    comps = [pool] + ([{'type': 'DecalSpawnTest', 'enabled': True, 'everyFrames': 1, 'fillGrid': 16, 'rotate': False}] if spawner else [])
    objs = copy.deepcopy(base) + [{'components': comps, 'id': nid, 'material': -1, 'mesh': -1, 'name': 'CostPool', 'position': [0.0, 0.0, 3.0],
                                   'rotation': [0.0, 0.0, 0.0], 'scale': [1.0, 1.0, 1.0]}]
    write(f'DecalPoolCostTmp_{name}.json', objs)
print('ok')
