"""에디터 재생 중 stat 기록(Editor/StatCapture)을 한 페이지 HTML 보고서로 정리한다.

사용:  python Tools/StatReport/stat_report.py <기록 폴더> [-o report.html]
기록 폴더는 logs/stat-capture/<씬>_<날짜-시각>/ (meta.txt, frames.csv, gpu.csv).
폴더를 생략하면 logs/stat-capture/ 에서 가장 최근 기록을 쓴다. 출력 기본값은 <기록 폴더>/report.html.

일시정지(state=Z) 프레임은 통계에서 뺀다. GPU 값은 같은 frame 번호의 CPU 프레임이 재생 중일 때만 쓴다.
표준 라이브러리만 쓴다.
"""
from __future__ import annotations

import argparse
import csv
import html
import json
import math
import statistics
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]

RENDER_COLUMNS = [
    ("draws", "드로우 호출"),
    ("shadow_draws", "그림자 드로우"),
    ("shadow_views", "그림자 뷰"),
    ("triangles", "삼각형 (메인 패스)"),
    ("draw_items", "드로우 항목 (컬링 전)"),
    ("culled", "절두체 컬링"),
    ("shadow_culled", "그림자 컬링"),
    ("pso_switches", "PSO 전환"),
    ("instanced_batches", "인스턴싱 배치"),
    ("particle_emitters", "파티클 이미터"),
    ("particles_spawned", "파티클 생성 요청"),
    ("particle_emitters_idle", "쉬는 파티클 이미터 (건너뜀)"),
    ("trails", "궤적"),
    ("objects", "오브젝트"),
]


def read_meta(path: Path) -> dict[str, str]:
    meta: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            meta[key.strip()] = value.strip()
    return meta


def read_csv(path: Path) -> tuple[list[str], list[list[str]]]:
    with path.open(encoding="utf-8-sig", newline="") as f:
        reader = csv.reader(f)
        header = next(reader)
        rows = [row for row in reader]
    return header, rows


def to_float(text: str) -> float | None:
    if text == "" or text is None:
        return None
    return float(text)


def percentile(sorted_values: list[float], p: float) -> float:
    if not sorted_values:
        return float("nan")
    k = (len(sorted_values) - 1) * p
    lo = math.floor(k)
    hi = math.ceil(k)
    if lo == hi:
        return sorted_values[int(k)]
    return sorted_values[lo] + (sorted_values[hi] - sorted_values[lo]) * (k - lo)


def section_columns(header: list[str], first: int) -> list[tuple[int, int, str]]:
    """'깊이|이름' 열들 → (열 인덱스, 깊이, 이름)."""
    out = []
    for i in range(first, len(header)):
        depth, _, name = header[i].partition("|")
        out.append((i, int(depth), name))
    return out


def summarize_sections(columns, rows, frame_ms_avg):
    """구간마다 프레임당 평균(없으면 0), p95, 최대, 나온 프레임 비율, 프레임 대비 %."""
    result = []
    n = len(rows)
    for index, depth, name in columns:
        values = []
        present = 0
        for row in rows:
            v = to_float(row[index]) if index < len(row) else None
            if v is None:
                values.append(0.0)
            else:
                values.append(v)
                present += 1
        if present == 0:
            continue
        values.sort()
        avg = sum(values) / n
        result.append({
            "name": name,
            "depth": depth,
            "avg": avg,
            "median": percentile(values, 0.5),
            "p95": percentile(values, 0.95),
            "max": values[-1],
            "presence": present / n,
            "share": avg / frame_ms_avg if frame_ms_avg > 0 else 0.0,
        })
    return result


def build(capture: Path) -> dict:
    meta = read_meta(capture / "meta.txt")
    f_header, f_rows = read_csv(capture / "frames.csv")
    g_header, g_rows = read_csv(capture / "gpu.csv")
    fi = {name: i for i, name in enumerate(f_header)}
    gi = {name: i for i, name in enumerate(g_header)}
    first_cpu_section = fi["trails"] + 1
    first_gpu_section = gi["gpu_ms"] + 1

    all_frames = len(f_rows)
    playing = [r for r in f_rows if r[fi["state"]] == "P"]
    paused = all_frames - len(playing)
    if not playing:
        raise SystemExit("재생 중(state=P) 프레임이 없습니다.")

    frame_state = {int(r[fi["frame"]]): r for r in f_rows}
    gpu_playing = []
    for r in g_rows:
        cpu_row = frame_state.get(int(r[gi["frame"]]))
        if cpu_row is not None and cpu_row[fi["state"]] == "P":
            gpu_playing.append(r)

    # ---- 프레임 시간 ----
    dt = [float(r[fi["dt_ms"]]) for r in playing]
    cpu = [float(r[fi["cpu_ms"]]) for r in playing]
    present_col = next((i for i, d, n in section_columns(f_header, first_cpu_section) if n == "Present"), None)
    present = [to_float(r[present_col]) or 0.0 if present_col is not None and present_col < len(r) else 0.0 for r in playing]
    cpu_work = [c - p for c, p in zip(cpu, present)]
    gpu = [float(r[gi["gpu_ms"]]) for r in gpu_playing]

    dt_sorted = sorted(dt)
    total_ms = sum(dt)
    avg_dt = total_ms / len(dt)
    worst_1pct = dt_sorted[-max(1, len(dt_sorted) // 100):]
    gpu_sorted = sorted(gpu)
    cpu_work_sorted = sorted(cpu_work)

    summary = {
        "frames": len(playing),
        "pausedFrames": paused,
        "playSeconds": total_ms / 1000.0,
        "avgFps": 1000.0 / avg_dt,
        "avgDt": avg_dt,
        "p50": percentile(dt_sorted, 0.5),
        "p95": percentile(dt_sorted, 0.95),
        "p99": percentile(dt_sorted, 0.99),
        "max": dt_sorted[-1],
        "low1Fps": 1000.0 / (sum(worst_1pct) / len(worst_1pct)),
        "cpuAvg": sum(cpu) / len(cpu),
        "cpuWorkAvg": sum(cpu_work) / len(cpu_work),
        "cpuWorkP95": percentile(cpu_work_sorted, 0.95),
        "presentAvg": sum(present) / len(present),
        "gpuAvg": sum(gpu) / len(gpu) if gpu else float("nan"),
        "gpuP95": percentile(gpu_sorted, 0.95) if gpu else float("nan"),
        "gpuMax": gpu_sorted[-1] if gpu else float("nan"),
        "gpuSamples": len(gpu),
        "vsyncFrames": sum(1 for r in playing if r[fi["vsync"]] == "1"),
        "over16": sum(1 for v in dt if v > 1000.0 / 60.0),
        "over33": sum(1 for v in dt if v > 1000.0 / 30.0),
    }
    view_sizes = {}
    for r in playing:
        key = f'{r[fi["view_w"]]}x{r[fi["view_h"]]}'
        view_sizes[key] = view_sizes.get(key, 0) + 1
    summary["viewSize"] = max(view_sizes, key=view_sizes.get)
    summary["viewSizes"] = len(view_sizes)

    # 병목 판정: GPU 가 프레임 간격 대부분을 쓰면 GPU, CPU 일(Present 대기 제외)이 그러면 CPU.
    gpu_ratio = summary["gpuAvg"] / avg_dt if gpu else 0.0
    cpu_ratio = summary["cpuWorkAvg"] / avg_dt
    if summary["vsyncFrames"] > len(playing) / 2 and gpu_ratio < 0.85 and cpu_ratio < 0.85:
        verdict = ("vsync", "VSync 제한", "GPU·CPU 모두 프레임 간격보다 여유가 있습니다. 프레임 속도는 모니터 주사율에 묶여 있습니다.")
    elif gpu_ratio >= 0.85 and gpu_ratio >= cpu_ratio:
        verdict = ("gpu", "GPU 병목", f"GPU 시간이 프레임 간격의 {gpu_ratio * 100:.0f}% 입니다. CPU 는 Present 에서 GPU 를 기다립니다 (평균 {summary['presentAvg']:.2f} ms).")
    elif cpu_ratio >= 0.85:
        verdict = ("cpu", "CPU 병목", f"CPU 일(Present 대기 제외)이 프레임 간격의 {cpu_ratio * 100:.0f}% 입니다. GPU 는 {gpu_ratio * 100:.0f}% 만 씁니다.")
    else:
        verdict = ("mixed", "뚜렷한 병목 없음", f"GPU {gpu_ratio * 100:.0f}%, CPU 일 {cpu_ratio * 100:.0f}% (프레임 간격 대비). 나머지는 계측 밖 시간(메시지 처리·ImGui 등)입니다.")
    summary["verdict"] = {"kind": verdict[0], "title": verdict[1], "detail": verdict[2], "gpuRatio": gpu_ratio, "cpuRatio": cpu_ratio}

    # ---- 초당 시계열 ----
    t = [float(r[fi["t_s"]]) for r in playing]
    frame_t = {int(r[fi["frame"]]): float(r[fi["t_s"]]) for r in playing}
    buckets: dict[int, dict[str, list[float]]] = {}
    for ts, d, c in zip(t, dt, cpu_work):
        b = buckets.setdefault(int(ts), {"dt": [], "cpu": [], "gpu": []})
        b["dt"].append(d)
        b["cpu"].append(c)
    for r in gpu_playing:
        ts = frame_t.get(int(r[gi["frame"]]))
        if ts is not None:
            buckets.setdefault(int(ts), {"dt": [], "cpu": [], "gpu": []})["gpu"].append(float(r[gi["gpu_ms"]]))
    seconds = []
    for second in sorted(buckets):
        b = buckets[second]
        if not b["dt"]:
            continue
        seconds.append({
            "t": second,
            "fps": len(b["dt"]) / (sum(b["dt"]) / 1000.0),
            "dt": sum(b["dt"]) / len(b["dt"]),
            "dtMax": max(b["dt"]),
            "cpu": sum(b["cpu"]) / len(b["cpu"]),
            "gpu": (sum(b["gpu"]) / len(b["gpu"])) if b["gpu"] else None,
        })

    # ---- 구간 ----
    cpu_sections = summarize_sections(section_columns(f_header, first_cpu_section), playing, avg_dt)
    gpu_sections = summarize_sections(section_columns(g_header, first_gpu_section), gpu_playing, avg_dt) if gpu_playing else []

    # ---- 끊김 (프레임 간격이 중앙값의 2배 이상이고 8 ms 이상 긴 프레임) ----
    median_dt = summary["p50"]
    cpu_cols = section_columns(f_header, first_cpu_section)
    medians = {}
    for index, depth, name in cpu_cols:
        vals = sorted((to_float(r[index]) or 0.0) if index < len(r) else 0.0 for r in playing)
        medians[index] = percentile(vals, 0.5)
    gpu_by_frame = {int(r[gi["frame"]]): float(r[gi["gpu_ms"]]) for r in gpu_playing}
    threshold = max(median_dt * 2.0, median_dt + 8.0)
    hitch_rows = [r for r in playing if float(r[fi["dt_ms"]]) >= threshold]
    hitch_rows.sort(key=lambda r: float(r[fi["dt_ms"]]), reverse=True)
    hitches = []
    for r in hitch_rows[:25]:
        excess = []
        for index, depth, name in cpu_cols:
            if depth == 0 and name in ("Engine::Render",):
                continue
            v = (to_float(r[index]) or 0.0) if index < len(r) else 0.0
            excess.append((v - medians[index], depth, name, v))
        excess.sort(reverse=True)
        top = [f"{n} +{e:.1f}" for e, d, n, v in excess[:3] if e > 0.5]
        frame = int(r[fi["frame"]])
        hitches.append({
            "t": float(r[fi["t_s"]]),
            "frame": frame,
            "dt": float(r[fi["dt_ms"]]),
            "cpu": float(r[fi["cpu_ms"]]),
            "gpu": gpu_by_frame.get(frame),
            "culprits": ", ".join(top) if top else "계측 구간 밖 (OS·드라이버·메시지 처리 등)",
        })
    summary["hitchCount"] = len(hitch_rows)
    summary["hitchThreshold"] = threshold

    # ---- 렌더 통계 ----
    render = []
    for key, label in RENDER_COLUMNS:
        if key not in fi:
            continue   # 예전 기록에 없는 열 (particle_emitters_idle 은 2026-12-10 추가)
        vals = [float(r[fi[key]]) for r in playing]
        render.append({"label": label, "avg": sum(vals) / len(vals), "max": max(vals), "min": min(vals)})

    # ---- 프레임 단위 시계열 (스파이크 차트용) ----
    per_frame = {"t": [round(v, 4) for v in t], "dt": [round(v, 3) for v in dt]}

    scenes = [v for k, v in sorted(meta.items()) if k.startswith("scene_")]
    return {
        "meta": meta,
        "scenes": scenes,
        "summary": summary,
        "seconds": seconds,
        "perFrame": per_frame,
        "cpuSections": cpu_sections,
        "gpuSections": gpu_sections,
        "hitches": hitches,
        "render": render,
    }


def clean(value):
    """JSON 에 넣을 수 있게 NaN·inf 를 None 으로."""
    if isinstance(value, float) and not math.isfinite(value):
        return None
    if isinstance(value, dict):
        return {k: clean(v) for k, v in value.items()}
    if isinstance(value, list):
        return [clean(v) for v in value]
    return value


def latest_capture() -> Path:
    root = REPO / "logs" / "stat-capture"
    dirs = [d for d in root.iterdir() if (d / "frames.csv").exists()] if root.exists() else []
    if not dirs:
        raise SystemExit(f"기록이 없습니다: {root}")
    return max(dirs, key=lambda d: d.stat().st_mtime)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("capture", nargs="?", help="기록 폴더 (생략하면 가장 최근)")
    parser.add_argument("-o", "--output", help="출력 HTML (기본: <기록 폴더>/report.html)")
    args = parser.parse_args()
    capture = Path(args.capture) if args.capture else latest_capture()
    data = build(capture)
    template = (Path(__file__).parent / "report_template.html").read_text(encoding="utf-8")
    title = f'{data["meta"].get("scene", "Scene")} 재생 stat — {data["meta"].get("start", "")}'
    payload = json.dumps(clean(data), ensure_ascii=False, allow_nan=False, default=str).replace("</", "<\\/")
    page = template.replace("__TITLE__", html.escape(title)).replace("__DATA__", payload)
    output = Path(args.output) if args.output else capture / "report.html"
    output.write_text(page, encoding="utf-8")
    s = data["summary"]
    print(f"{output}")
    print(f'재생 {s["playSeconds"]:.1f} s, {s["frames"]} 프레임 (일시정지 {s["pausedFrames"]}) | 평균 {s["avgFps"]:.1f} FPS ({s["avgDt"]:.2f} ms) | '
          f'p99 {s["p99"]:.2f} ms | 1% low {s["low1Fps"]:.1f} FPS | CPU 일 {s["cpuWorkAvg"]:.2f} ms | GPU {s["gpuAvg"]:.2f} ms | {s["verdict"]["title"]}')


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    main()
