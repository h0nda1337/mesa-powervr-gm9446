#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Recompute timing and sampling checks for the longer off-display rose run."""
import argparse
import json
from pathlib import Path
import re

HZ = 30
STEP_NS = 10**9 // HZ
MOVING = 45 * HZ
SAMPLES = [0, 1] + [i+1 for i in range(3*HZ, MOVING+1, 3*HZ)]
SCENE = "stage=scene renderer=zink (PowerVR Rogue GM9446) mesa=22.1.7 depth=24 triangles=49200"
READER = "stage=reader format=RGBA8 size=1080x2400"
RESULT = "result=gm9446_sustain_ok"


def percentile(values, p):
    return sorted(values)[(len(values)*p + 99)//100 - 1]


def summary(rows):
    if not rows:
        raise RuntimeError("Empty interval")
    ready = [t[3] for t in rows]
    stages = list(zip(*[(a, b-a, c-b, d-c) for a, b, c, d in rows]))
    return {
        "frames": len(rows), "p50_ns": percentile(ready, 50), "p95_ns": percentile(ready, 95),
        "p99_ns": percentile(ready, 99), "max_ns": max(ready),
        "late": sum(x >= STEP_NS for x in ready), "skipped": sum(x // STEP_NS for x in ready),
        "phase_p95_ns": [percentile(s, 95) for s in stages],
    }


def parse(output, status, endpoints=False):
    if status != 0:
        raise RuntimeError("Long preview failed")
    lines = iter(s for s in output.splitlines() if s.startswith(("stage=", "result=")))
    if next(lines, None) != READER or next(lines, None) != SCENE:
        raise RuntimeError("Wrong long preview target")

    def require(pattern):
        m = re.fullmatch(pattern, next(lines, ""))
        if not m:
            raise RuntimeError("Missing or malformed long preview record")
        return m

    rows, points = [], []
    for i in range(MOVING+2):
        m = require(rf"stage=interval index={i} ns=(\d{{1,11}}),(\d{{1,11}}),(\d{{1,11}}),(\d{{1,11}})")
        a, b, c, d = map(int, m.groups())
        if not (a <= b <= c <= d and d > a) or (i < 2 and a):
            raise RuntimeError("Invalid interval clock")
        rows.append([a, b, c, d])
    samples = [0, 1, MOVING+1] if endpoints else SAMPLES
    for i in samples:
        m = require(rf"stage=checkpoint index={i} center=([a-f0-9]{{8}}) border=([a-f0-9]{{8}}) "
                    r"peak_kib=([1-9]\d{0,8})")
        if m[2] != "efd30b5e" or (i < 2 and m[1] != "fc4e5a3f"):
            raise RuntimeError("Unexpected static dial or initial rose")
        if points and int(m[3]) < points[-1][3]:
            raise RuntimeError("Peak resident memory decreased")
        points.append([i, m[1], m[2], int(m[3])])
    if len({q[1] for q in points}) != len(samples) - 1:
        raise RuntimeError("Repeated moving checkpoints")
    m = require(r"stage=sustain moving=1350 hz=30 skipped=(\d{1,5}) buffers=([2-8]) "
                r"sync_files=(\d{1,4}) stride=(\d{4,5})")
    missed, buffers, fences, stride = map(int, m.groups())
    result = summary(rows[2:])
    if (not 1080 <= stride <= 65536 or fences > len(rows) or missed != result["skipped"] or
            next(lines, None) != RESULT or next(lines, None) is not None):
        raise RuntimeError("Incomplete long preview or inconsistent skip count")
    return {"reader": READER, "scene": SCENE, "result": RESULT, "buffers": buffers,
            "sampling": "endpoints" if endpoints else "periodic",
            "sync_files": fences, "stride": stride, "checkpoints": points,
            "ns": rows, "summary": result}


def replay(trace):
    if (trace["exit"] != 0 or trace["removed"] is not True or
            not re.fullmatch("[0-9a-f]{64}", trace["sha256"]) or
            trace["build"] != "CPH2205_11_F.72"):
        raise RuntimeError("Missing provenance or cleanup confirmation")
    rows = [trace["reader"], trace["scene"]]
    for i, row in enumerate(trace["ns"]):
        rows.append(f"stage=interval index={i} ns=" + ",".join(map(str, row)))
    for idx, center, border, peak in trace["checkpoints"]:
        rows.append(f"stage=checkpoint index={idx} center={center} border={border} peak_kib={peak}")
    rows.append(f"stage=sustain moving=1350 hz=30 skipped={trace['summary']['skipped']} "
                f"buffers={trace['buffers']} sync_files={trace['sync_files']} stride={trace['stride']}")
    rows.append(trace["result"])
    clean = parse("\n".join(rows), 0, endpoints=trace["sampling"] == "endpoints")
    if any(trace[k] != v for k, v in clean.items()):
        raise RuntimeError("Changed long preview measurements")
    return clean


def report(trace):
    m = trace["summary"]
    print(f"30 Hz sampling={trace['sampling']} frames={m['frames']} late={m['late']} skipped={m['skipped']} "
          f"p50_ms={m['p50_ns']/1e6:.3f} p95_ms={m['p95_ns']/1e6:.3f} "
          f"p99_ms={m['p99_ns']/1e6:.3f} max_ms={m['max_ns']/1e6:.3f}")
    print("p95_ms wake/swap/acquire/fence " + " ".join(f"{x/1e6:.3f}" for x in m["phase_p95_ns"]))
    print("peak_kib first/last", trace["checkpoints"][0][3], trace["checkpoints"][-1][3])
    for i in range(3):
        section = summary(trace["ns"][2+i*450:2+(i+1)*450])
        print(f"segment={i+1} frames=450 p95_ms={section['p95_ns']/1e6:.3f} "
              f"late={section['late']} skipped={section['skipped']}")
    detail = after_checkpoints(trace)
    print(f"post-check slots in slowest 14={detail['hits']} "
          f"mean_wake_ms={detail['wake_ns']/1e6:.3f} mean_ready_ms={detail['ready_ns']/1e6:.3f} "
          f"mean_ready_other_ms={detail['other_ns']/1e6:.3f}")


def after_checkpoints(trace):
    """Use the same 14 moving-frame indices even if CPU reads are disabled."""
    rows = trace["ns"][2:]
    indices = {i-1 for i in SAMPLES[2:-1]}  # 90..1260, zero-based moving frames
    slow = set(sorted(range(len(rows)), key=lambda i: -rows[i][3])[:len(indices)])
    total = sum(rows[i][3] for i in indices)
    return {"hits": len(slow & indices),
            "wake_ns": sum(rows[i][0] for i in indices) / len(indices),
            "ready_ns": total / len(indices),
            "other_ns": (sum(row[3] for row in rows) - total) / (len(rows) - len(indices))}


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("trace", type=Path, nargs="+")
    args = cli.parse_args()
    try:
        for file in args.trace:
            print(file.name)
            report(replay(json.loads(file.read_text(encoding="utf-8"))))
    except (OSError, RuntimeError, ValueError, KeyError, TypeError, IndexError) as exc:
        cli.error(str(exc))
