# 비용 측정용 임시 씬: Decal.json 의 데칼을 지우고 얼룩 데칼 N 개(크기 1 m, 간격 0.75 m 격자 — 서로 겹침)를 (0,0,3) 둘레에 놓음.
# 종류: color (색만), rough (색 + 거칠기 = 기본값), normal (색 + 노멀 + 거칠기). N = 8 (4×2), 64 (8×8), 256 (16×16).
# 결과 DecalCostTmp_<종류><N>.json 은 측정 뒤 지움 (기능 테스트 맵은 Decal.json 하나).
import json, copy, sys
import os
P=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../../Projects').replace('\\','/') + '/SherlockTestScenes/Assets/Scenes/'
s=json.load(open(P+'Decal.json',encoding='utf-8-sig'))
isdecal=lambda o: o.get('components') and o['components'][0].get('type')=='Decal'
tmpl=[o for o in s['objects'] if isdecal(o)][0]
# 6단계에서 Decal.json 에 G 자리(WallG, 풀 PoolG_BulletHoles)가 늘었으므로 함께 빼서 처음 측정 때와 같은 씬을 만듦
base=[o for o in s['objects'] if not isdecal(o) and (o.get('components') or [{}])[0].get('type')!='DecalPool' and o['name']!='WallG']
nid=max(o['id'] for o in s['objects'])+1
for n,(cols,rows) in {8:(4,2),64:(8,8),256:(16,16)}.items():
    for var in ['color','rough','normal']:
        objs=copy.deepcopy(base); k=nid
        for r in range(rows):
            for c in range(cols):
                o=copy.deepcopy(tmpl); o['id']=k; k+=1; o['name']=f'CostDecal{r}_{c}'
                o['position']=[(c-(cols-1)/2)*0.75, 0.0, 3+(r-(rows-1)/2)*0.75]
                d=o['components'][0]; d['size']=[1.0,1.0,1.0]
                d['baseColorTexture']='asset:Textures\\Decal\\DecalStain.png'
                d['affectNormal']= var=='normal'; d['affectRoughness']= var!='color'
                d['normalTexture']='asset:Textures\\Decal\\DecalCrackNormal.png' if var=='normal' else ''
                objs.append(o)
        t=copy.deepcopy(s); t['objects']=objs
        json.dump(t,open(P+f'DecalCostTmp_{var}{n}.json','w',encoding='utf-8'),indent=1)
print('ok')
