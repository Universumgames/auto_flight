#!/usr/bin/env python3
"""
Plot the output of the CoveredPolygon tests (test/route_planner/covered_polygon_test.cpp).

Usage:
    ./build_native/flight_controller_test --gtest_filter='CoveredPolygon*'
    python3 test/route_planner/plot_covered_polygon.py covered_polygon_evolution.json [--save out.png]

    ./build_native/flight_controller_test --gtest_filter='*CoveredPolygonBenchmark*' --gtest_also_run_disabled_tests
    python3 test/route_planner/plot_covered_polygon.py covered_polygon_benchmark.json [--save out.png]

    # on the ESP32 (serial console of the flight controller firmware):
    cmd> bench_covered_polygon all            (or: bench_covered_polygon [quads] [footprint_m] [gap_rate])
    idf.py monitor | tee bench.log            -> python3 test/route_planner/plot_covered_polygon.py bench.log

covered_polygon_evolution.json: one small plot per added quad. The covered polygon is filled (holes cut out
and outlined in red), the quad added in that step is drawn as a dashed outline.

covered_polygon_benchmark.json: four plots over the number of added quads, one line per footprint size
(color) and gap rate (line style): time per addCoveredQuad, time per add over the polygon's vertex count,
heap retained by the polygon (solid) and peak extra heap of a single add (dotted), number of holes.
"""

import argparse
import json
import math
import sys

import matplotlib.pyplot as plt
from matplotlib.patches import PathPatch, Polygon
from matplotlib.path import Path

FILL = "#9ecae1"
OUTLINE = "#2a78d6"
HOLE = "#d62728"
QUAD = "#222222"

SIZE_COLORS = ["#2a78d6", "#eb6834", "#1baf7a", "#4a3aa7", "#c9a227"]
GAP_STYLES = ["-", "--", ":", "-."]


def ring_path(points, reverse=False):
    pts = list(reversed(points)) if reverse else list(points)
    verts = pts + [pts[0]]
    codes = [Path.MOVETO] + [Path.LINETO] * (len(pts) - 1) + [Path.CLOSEPOLY]
    return verts, codes


def plot_evolution(data):
    steps = data["steps"]
    cols = min(6, len(steps))
    rows = math.ceil(len(steps) / cols)

    all_points = [p for s in steps for p in s["quad"] + s["outer"]]
    xs = [p[0] for p in all_points]
    ys = [p[1] for p in all_points]
    pad = 0.05 * max(max(xs) - min(xs), max(ys) - min(ys))
    xlim = (min(xs) - pad, max(xs) + pad)
    ylim = (min(ys) - pad, max(ys) + pad)

    fig, axes = plt.subplots(rows, cols, figsize=(2.6 * cols, 2.9 * rows), squeeze=False)
    for ax in axes.flat:
        ax.set_visible(False)

    for ax, step in zip(axes.flat, steps):
        ax.set_visible(True)
        verts, codes = [], []
        if step["outer"]:
            v, c = ring_path(step["outer"])
            verts += v
            codes += c
        for hole in step["holes"]:
            v, c = ring_path(hole)
            verts += v
            codes += c
        if verts:
            # even-odd fill so the holes are cut out regardless of their winding
            path = Path(verts, codes)
            ax.add_patch(PathPatch(path, facecolor=FILL, edgecolor=OUTLINE, linewidth=1.0, fill=True))
        for hole in step["holes"]:
            ax.add_patch(Polygon(hole, closed=True, fill=False, edgecolor=HOLE, linewidth=1.4))
        ax.add_patch(Polygon(step["quad"], closed=True, fill=False, edgecolor=QUAD, linewidth=1.2, linestyle="--"))

        ax.set_xlim(*xlim)
        ax.set_ylim(*ylim)
        ax.set_aspect("equal")
        ax.tick_params(labelsize=6)
        ax.set_title(
            f"{step['step']}: {step['label']}\n"
            f"+{step['addedArea']:.0f} m², total {step['coveredArea']:.0f} m²\n"
            f"{len(step['outer'])} verts, {len(step['holes'])} holes ({abs(step['holesArea']):.0f} m²)",
            fontsize=7,
        )

    fig.suptitle("CoveredPolygon: evolution per added quad (dashed = quad of this step, red = holes)", fontsize=10)
    fig.tight_layout()
    return fig


def plot_benchmark(data):
    runs = data["runs"]
    sizes = sorted({r["footprintMeters"] for r in runs})
    gaps = sorted({r["gapRate"] for r in runs})

    fig, ((ax_time, ax_vert), (ax_mem, ax_holes)) = plt.subplots(2, 2, figsize=(13, 8.5))

    for run in runs:
        color = SIZE_COLORS[sizes.index(run["footprintMeters"]) % len(SIZE_COLORS)]
        style = GAP_STYLES[gaps.index(run["gapRate"]) % len(GAP_STYLES)]
        label = f"{run['footprintMeters']:.0f} m, {run['gapRate'] * 100:.0f} % gaps"
        s = run["samples"]
        quads = [x["quads"] for x in s]

        ax_time.plot(quads, [x["meanAddMicros"] for x in s], color=color, linestyle=style, label=label)
        ax_vert.plot([x["vertices"] for x in s], [x["meanAddMicros"] for x in s], color=color, linestyle=style,
                     marker=".", markersize=3, label=label)
        ax_mem.plot(quads, [x["retainedBytes"] / 1024 for x in s], color=color, linestyle=style, label=label)
        ax_mem.plot(quads, [x["peakWorkingBytes"] / 1024 for x in s], color=color, linestyle=style, alpha=0.45,
                    linewidth=0.9)
        ax_holes.plot(quads, [x["holes"] for x in s], color=color, linestyle=style, label=label)

    ax_time.set(title="Mean time per addCoveredQuad", xlabel="quads added", ylabel="µs")
    ax_vert.set(title="Time per add over polygon complexity", xlabel="vertices (outer shape + holes)", ylabel="µs")
    ax_mem.set(title="Heap: retained by polygon (bold) / peak extra during one add (faint)",
               xlabel="quads added", ylabel="KiB")
    ax_holes.set(title="Holes left in the covered polygon", xlabel="quads added", ylabel="holes")
    for ax in (ax_time, ax_vert, ax_mem, ax_holes):
        ax.grid(alpha=0.3)
    ax_time.legend(fontsize=7, ncol=1)

    heap_note = "" if data.get("heapTracking", True) else " (heap tracking unavailable: memory is 0)"
    fig.suptitle(f"CoveredPolygon benchmark, {data.get('device', 'host') if 'device' in data else ''} "
                 f"{data.get('buildType', '?')}{heap_note}", fontsize=11)
    fig.tight_layout()
    return fig


def parse_device_log(text):
    """Collects the CPB_ lines the bench_covered_polygon console command prints into the benchmark format."""
    runs = {}
    info = {}
    for line in text.splitlines():
        # the monitor may prefix lines (timestamps, colors), so search for the marker
        for marker in ("CPB_INFO,", "CPB_SAMPLE,", "CPB_DONE,"):
            pos = line.find(marker)
            if pos >= 0:
                fields = line[pos:].strip().split(",")
                break
        else:
            continue
        kind = fields[0]
        if kind == "CPB_INFO" and len(fields) >= 6:
            info = {"cpuMHz": int(fields[1]), "optimization": fields[2], "freeHeap": int(fields[3])}
        elif kind == "CPB_SAMPLE" and len(fields) >= 13:
            key = (float(fields[1]), float(fields[2]))
            run = runs.setdefault(key, {"footprintMeters": key[0], "gapRate": key[1], "samples": []})
            run["samples"].append({
                "quads": int(fields[3]), "meanAddMicros": float(fields[4]), "maxAddMicros": float(fields[5]),
                "totalMillis": float(fields[6]), "retainedBytes": int(fields[7]),
                "peakWorkingBytes": int(fields[8]), "vertices": int(fields[9]), "holes": int(fields[10]),
                "coveredM2": float(fields[11]), "holesM2": float(fields[12]),
            })
        elif kind == "CPB_DONE" and len(fields) >= 7:
            key = (float(fields[1]), float(fields[2]))
            if key in runs:
                runs[key]["stopReason"] = fields[6]
    if not runs:
        sys.exit("no CPB_SAMPLE lines found")
    for (footprint, gap), run in sorted(runs.items()):
        reason = run.get("stopReason", "missing CPB_DONE")
        if reason != "completed":
            print(f"note: {footprint:.0f} m / {gap * 100:.0f} % gaps stopped after "
                  f"{run['samples'][-1]['quads']} quads ({reason})")
    build = f"ESP32 {info.get('cpuMHz', '?')} MHz, {info.get('optimization', '?')}"
    return {"kind": "benchmark", "buildType": build, "heapTracking": True,
            "runs": [run for _, run in sorted(runs.items())]}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("file", help="covered_polygon_evolution.json, covered_polygon_benchmark.json or a serial "
                                     "log containing the CPB_ lines of the bench_covered_polygon console command")
    parser.add_argument("--save", help="write the figure to this file instead of showing it")
    args = parser.parse_args()

    with open(args.file, errors="replace") as f:
        text = f.read()
    try:
        data = json.loads(text)
    except json.JSONDecodeError:
        data = parse_device_log(text)  # serial log of the bench_covered_polygon console command

    kind = data.get("kind")
    if kind == "evolution":
        fig = plot_evolution(data)
    elif kind == "benchmark":
        fig = plot_benchmark(data)
    else:
        sys.exit(f"unknown file kind {kind!r}")

    if args.save:
        fig.savefig(args.save, dpi=150)
        print(f"wrote {args.save}")
    else:
        plt.show()


if __name__ == "__main__":
    main()
