#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check and summarize the two fixed-size rose-pace phases, without ADB."""
import argparse
import json
from math import ceil
from pathlib import Path
import re
from statistics import median

WARM = 8
SAMPLES = 60
COUNT = WARM + SAMPLES
PIXELS = 1080 * 2400
SCENES = ("resident", "upload")
COLUMNS = ("texture", "draw_swap", "acquire", "wait", "after_ready")
RENDERERS = {"stock": "PowerVR Rogue GM9446", "zink": "zink (PowerVR Rogue GM9446)"}


def verified_pixels(i):
    return PIXELS if i in (0, 1, COUNT - 1) else 0


def parse(output, driver, upload_first):
    """Reject partial, stale, reordered or mixed-process traces. Keep no raw device logs."""
    lines = [line for line in output.splitlines() if line.startswith(("stage=", "sample=", "result="))]
    if driver not in RENDERERS or len(lines) != 5 + 2 * COUNT:
        raise ValueError("Wrong driver or incomplete timing report")
    order = SCENES[::-1] if upload_first else SCENES
    if (lines[0] != "stage=reader format=RGBA8 size=1080x2400" or
            lines[1] != f"stage=pace driver={driver} renderer={RENDERERS[driver]}" or
            lines[-1] != "result=gm9446_pace_ok"):
        raise ValueError("Unexpected renderer, reader or result")
    header = re.fullmatch(
        rf"stage=timing first={order[0]} warm={WARM} samples={SAMPLES} init_ns=([0-9]+)", lines[2])
    queue = re.fullmatch(r"stage=queue buffers=([0-9]+) sync_files=([0-9]+) stride=([0-9]+)", lines[-2])
    if not header or not queue:
        raise ValueError("Unexpected timing header or queue")
    buffers, sync_files, stride = map(int, queue.groups())
    trace = {"driver": driver, "first": order[0], "init_ns": int(header[1]),
             "buffers": buffers, "sync_files": sync_files, "stride": stride, "ns": {}}
    for block, mode in enumerate(order):
        rows = []
        for i in range(COUNT):
            line = lines[3 + block * COUNT + i]
            match = re.fullmatch(rf"sample={mode},{i}," + r"([0-9]+)," * 5 + r"([0-9]+)", line)
            if not match or int(match[6]) != verified_pixels(i):
                raise ValueError(f"Missing or malformed {mode} frame {i}")
            rows.append(list(map(int, match.groups()[:5])))
        trace["ns"][mode] = rows
    validate(trace)
    return trace


def validate(trace):
    if trace["driver"] not in RENDERERS or trace["first"] not in SCENES:
        raise ValueError("Unknown comparison")
    minimum = 1 if trace["driver"] == "stock" else 2
    if (not minimum <= trace["buffers"] <= 8 or not 0 <= trace["sync_files"] <= 2 * COUNT or
            not 1080 <= trace["stride"] <= 65536 or not 0 < trace["init_ns"] < 45_000_000_000):
        raise ValueError("Invalid queue or initialization")
    if set(trace["ns"]) != set(SCENES):
        raise ValueError("Missing comparison")
    elapsed = trace["init_ns"]
    for rows in trace["ns"].values():
        if len(rows) != COUNT:
            raise ValueError("Incomplete frame sequence")
        for row in rows:
            if (len(row) != len(COLUMNS) or any(type(v) is not int or v < 0 for v in row)
                    or sum(row[:4]) == 0):
                raise ValueError("Invalid duration")
            elapsed += sum(row)
    if elapsed >= 45_000_000_000:
        raise ValueError("Durations exceed the process timeout")


def stats(values):
    """p95 by nearest rank. Round only on output. All input durations are ns."""
    vals = sorted(values)
    return {"n": len(vals), "p50_ms": round(median(vals) / 1e6, 3),
            "p95_ms": round(vals[ceil(.95 * len(vals)) - 1] / 1e6, 3),
            "max_ms": round(vals[-1] / 1e6, 3),
            "over_60hz": sum(x * 60 > 1_000_000_000 for x in vals)}


def summarize(traces):
    if not traces:
        raise ValueError("Supply at least one trace")
    for trace in traces:
        validate(trace)
    result = {}
    for driver in RENDERERS:
        group = [t for t in traces if t["driver"] == driver]
        if not group:
            continue
        if len({t.get("sha256") for t in group}) != 1:
            raise ValueError(f"Multiple {driver} builds, compare their results separately")
        item = {"processes": len(group), "init": stats([t["init_ns"] for t in group])}
        for mode in SCENES:
            first = [sum(t["ns"][mode][0][:4]) for t in group if t["first"] == mode]
            rows = [r for t in group for r in t["ns"][mode][WARM:]]
            item[mode] = {"ready": stats([sum(r[:4]) for r in rows]),
                          "first_draw": stats(first) if first else None}
            for i, col in enumerate(COLUMNS):
                item[mode][col] = stats([r[i] for r in rows])
        result[driver] = item
    return result


def report(traces, detail=False):
    result = summarize(traces)
    if detail:
        print(json.dumps(result, indent=2))
        return
    for driver, item in result.items():
        print(f"{driver} | processes={item['processes']} | init_p50={item['init']['p50_ms']} ms")
        for mode in SCENES:
            s = item[mode]["ready"]
            print(f"  {mode:>8} | n={s['n']} | ready_ms p50={s['p50_ms']} "
                  f"p95={s['p95_ms']} max={s['max_ms']} | over_16.67ms={s['over_60hz']}")
    print("Serialized texture-to-ready time. Excludes CPU verification. Not display FPS.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traces", type=Path, nargs="+")
    parser.add_argument("--detail", action="store_true")
    args = parser.parse_args()
    paths = []
    for entry in args.traces:
        paths.extend(sorted(entry.glob("*.json")) if entry.is_dir() else [entry])
    if not paths or len({p.resolve() for p in paths}) != len(paths):
        parser.error("expected distinct JSON files or a nonempty directory")
    try:
        report([json.loads(p.read_text(encoding="utf-8")) for p in paths], args.detail)
    except (ValueError, TypeError, KeyError, OSError) as exc:
        parser.error(f"Cannot summarize these traces: {exc}")
