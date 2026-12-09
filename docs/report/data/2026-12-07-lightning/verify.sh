#!/bin/bash
# 낙뢰 검증·측정 실행 모음 (docs/features/lightning/lightning-record.html). 저장소 루트에서 Git Bash 로 실행.
#   bash docs/report/data/2026-12-07-lightning/verify.sh <출력 폴더>
# 모든 실행은 --particle-step=0.0166667 (효과 dt 고정 → 실행마다 같은 화면). 씬 뷰 732×445.
# Lightning.json: BoltNear 는 프레임 35 쯤 선도, 36 에 첫 뇌격. BoltFar 는 95 쯤 선도, 96 부터 뇌격.
set -u
OUT=${1:?출력 폴더}
mkdir -p "$OUT"
HERE=$(dirname "$0")
P=Projects/SherlockTestScenes/SherlockTestScenes.sherlock
E=./x64/Debug/SherlockEditor.exe
run() { local name=$1; shift; $E --project=$P --particle-step=0.0166667 --screenshot="$OUT/$name.png" "$@" > "$OUT/$name.log" 2>&1; }
d() { python -I "$HERE/diff.py" "$OUT/$1.png" "$OUT/$2.png"; }        # 다른 픽셀 수
b() { python -I "$HERE/boltsum.py" "$OUT/$1.png" "$OUT/$2.png"; }     # (on − off) 밝기 합

# 결정성·백엔드
run det1 --scene=Lightning.json --exit-after=36
run det2 --scene=Lightning.json --exit-after=36
run d12a --scene=Lightning.json --exit-after=36 --backend=d3d12
run d12b --scene=Lightning.json --exit-after=36 --backend=d3d12
echo "D3D11 두 번: $(d det1 det2)"; echo "D3D12 두 번: $(d d12a d12b)"; echo "D3D11 vs D3D12: $(d det1 d12a)"

# TAA 앞·뒤 (번쩍임 끄고 띠만, --lightning=0 과의 차이)
for f in 36 95 97; do
  run off_$f --scene=Lightning.json --exit-after=$f --lightning=0
  run band_$f --scene=Lightning.json --exit-after=$f --lightning-flash=0
  run pre_$f --scene=Lightning.json --exit-after=$f --lightning-flash=0 --lightning-pre-taa=1
  run t0off_$f --scene=Lightning.json --exit-after=$f --lightning=0 --taa=0
  run t0band_$f --scene=Lightning.json --exit-after=$f --lightning-flash=0 --taa=0
  echo "f$f TAA 뒤: $(b off_$f band_$f)"; echo "f$f TAA 앞: $(b off_$f pre_$f)"; echo "f$f TAA 끔: $(b t0off_$f t0band_$f)"
done

# 번쩍임 + 띠가 TAA 를 지나며 줄어드는지
for f in 36 40; do
  run full_$f --scene=Lightning.json --exit-after=$f
  run t0full_$f --scene=Lightning.json --exit-after=$f --taa=0
  echo "f$f 전체 TAA 켬: $(b off_$f full_$f)"; echo "f$f 전체 TAA 끔: $(b t0off_$f t0full_$f)"
done 2>/dev/null

# 낙뢰가 끝난 뒤 (f80·f140): 띠만 / 번쩍임 포함 / TAA 끔
for f in 80 140; do
  run off${f}a --scene=Lightning.json --exit-after=$f --lightning=0
  run off${f}b --scene=Lightning.json --exit-after=$f --lightning=0
  run band$f --scene=Lightning.json --exit-after=$f --lightning-flash=0
  run full$f --scene=Lightning.json --exit-after=$f
  run t0off$f --scene=Lightning.json --exit-after=$f --lightning=0 --taa=0
  run t0full$f --scene=Lightning.json --exit-after=$f --taa=0
  echo "f$f 끔 두 번: $(d off${f}a off${f}b)  띠만: $(d off${f}a band$f)  번쩍임 포함: $(d off${f}a full$f)  TAA 끔: $(d t0off$f t0full$f)"
done

# 그리기 목록 캐시
run cache --scene=Lightning.json --exit-after=120 --verify-draw-list-cache=1
run rb_on --scene=Lightning.json --exit-after=120
run rb_off --scene=Lightning.json --exit-after=120 --lightning=0
grep -ho "drawListRebuilds=[^ ]* drawListVerify=[^ ]*" "$OUT/cache.log" "$OUT/rb_on.log" "$OUT/rb_off.log"

# 포워드·재생·미리보기·비·하늘
run fwd --scene=Lightning.json --exit-after=36 --deferred=0
run play --scene=Lightning.json --exit-after=46 --play=1 --frame-dt=0.0166667
run preview --scene=Lightning.json --exit-after=36 --select="Main Camera"
run rain --scene=LightningRain.json --exit-after=36 --rain-time=5
run sky --scene=LightningSky.json --exit-after=36
run skyoff --scene=LightningSky.json --exit-after=36 --lightning=0
grep -ho "path=[^ ]*\|lightning=[^ ]* lightningPoints=[^ ]* lightningLights=[^ ]* lightningFlash=[^ ]*" "$OUT/fwd.log" "$OUT/play.log" "$OUT/preview.log"

# 비용 (timings.csv): 낙뢰 중 28 프레임 평균, Debug·Release × 켬·끔 × 3 라운드
for cfg in Debug Release; do for r in 1 2 3; do for mode in on off; do
  extra=""; [ $mode = off ] && extra="--lightning=0"
  ./x64/$cfg/SherlockEditor.exe --project=$P --scene=Lightning.json --particle-step=0.0166667 --exit-after=60 --avg-frames=28 $extra > "$OUT/${cfg}_${mode}_$r.log" 2>&1
done; done; done

# 추가 (targetSpread, 기록 12장): 낙뢰마다 낙하 지점이 바뀌는지 — 네 낙뢰의 첫 뇌격을 위에서·기본 카메라로
for f in 37 109 185 261; do
  run spread_top_$f --scene=LightningSpread.json --exit-after=$f --lightning-flash=0 --cam-look="6,70,-30;6,0,12"
  run spread_$f --scene=LightningSpread.json --exit-after=$f
done
run spread_109b --scene=LightningSpread.json --exit-after=109
echo "LightningSpread 두 번 (프레임 109): $(d spread_109 spread_109b)"
