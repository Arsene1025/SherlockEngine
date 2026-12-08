#!/bin/bash
# 처음 돌리는 경로 확인: ID 로 찾는 오브젝트 초점 · 포워드 경로 CoC · 단계 썸네일 · DOF + 블룸(+블러·모션 블러) · 저장 왕복.
# 블룸·블러는 덮어쓰기 플래그가 없어 씬의 임시 사본 (_tmp*.json, 씬 폴더에 만들고 끝나면 지움) 으로 켬.
# usage: extra2.sh <out dir>
ROOT=/c/Users/User/Desktop/SherlockEngine
EXE="${EXE:-$ROOT/x64/Debug/SherlockEditor.exe}"; OUT="$(realpath -m "$1")"; mkdir -p "$OUT"
PROJ='C:\Users\User\Desktop\SherlockEngine\Projects\SherlockTestScenes\SherlockTestScenes.sherlock'
SC=$ROOT/Projects/SherlockTestScenes/Assets/Scenes
LOOK=("--cam-look=0,1.4,0;0,1.4,10" --cam-fov=20)
shot() { # name scene flags...
  local name=$1 scene=$2; shift 2
  "$EXE" --project="$PROJ" --scene=$scene --exit-after=40 --frame-dt=0.0166667 --screenshot="$(cygpath -w "$OUT/$name.png")" "$@" > "$OUT/$name.log" 2>&1
  echo "$name rc=$? errors=$(grep -E '\[오류\]|\[경고\]' "$OUT/$name.log" | grep -vc 'Live ID3D') scratch=$(grep -c '후처리 스크래치' "$OUT/$name.log") $(grep -o 'dof=[0-9] dofFocus=[^ ]* dofTarget=[^ ]* dofFStop=[^ ]*' "$OUT/$name.log")"
}
shot id_v23 DepthOfField.json --backend=d3d12 --dof-focus-mode=object --debug-view=23 "${LOOK[@]}"
shot fwd_v23 DepthOfField.json --backend=d3d12 --deferred=0 --debug-view=23 "${LOOK[@]}"
shot fwd_v0 DepthOfField.json --backend=d3d12 --deferred=0 "${LOOK[@]}"
shot stages DepthOfField.json --backend=d3d12 --post-stages=1 "${LOOK[@]}"
python - "$(cygpath -w "$SC")" <<'PY'
import json,sys,os
d=sys.argv[1]; s=json.load(open(os.path.join(d,'DepthOfField.json'),encoding='utf-8-sig'))
for name,extra in (('_tmpDofBloom.json',{'bloomEnabled':True}),('_tmpDofAll.json',{'bloomEnabled':True,'blurEnabled':True,'motionBlurEnabled':True})):
    t=json.loads(json.dumps(s)); t['environment']['postProcess'].update(extra)
    open(os.path.join(d,name),'w',encoding='utf-8').write(json.dumps(t,indent=2,ensure_ascii=False))
PY
for b in d3d12 d3d11; do
  shot ${b}_bloom _tmpDofBloom.json --backend=$b "${LOOK[@]}"
  shot ${b}_bloom_off _tmpDofBloom.json --backend=$b --dof=0 "${LOOK[@]}"
  shot ${b}_all _tmpDofAll.json --backend=$b "${LOOK[@]}"
done
rm -f "$SC/_tmpDofBloom.json" "$SC/_tmpDofAll.json"
# 저장 왕복: 불러온 씬을 그대로 저장해 DOF 키 12 개가 같은지
shot save DepthOfField.json --backend=d3d12 --save="$(cygpath -w "$OUT/saved.json")" "${LOOK[@]}"
python - "$(cygpath -w "$SC/DepthOfField.json")" "$(cygpath -w "$OUT/saved.json")" <<'PY'
import json,sys
a=json.load(open(sys.argv[1],encoding='utf-8-sig'))['environment']['postProcess']; b=json.load(open(sys.argv[2],encoding='utf-8-sig'))['environment']['postProcess']
keys=[k for k in a if k.startswith('dof')]
print('save round trip: %d dof keys,' % len(keys), 'mismatch:', [(k,a[k],b.get(k)) for k in keys if abs(float(a[k])-float(b.get(k,-999)))>1e-6] or 'none')
PY
