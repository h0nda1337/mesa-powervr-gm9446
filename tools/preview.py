#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Checks for the 3D scene, separate from the exact-color reference tests."""
import hashlib
import re
import struct
import tempfile
import zlib
from pathlib import Path


def parse(output, status):
    if status:
        raise RuntimeError("Preview process failed")
    lines = iter(s for s in output.splitlines() if s.startswith(("stage=", "result=")))

    def require(pattern):
        found = re.fullmatch(pattern, next(lines, ""))
        if not found:
            raise RuntimeError("Missing or unexpected preview record")
        return found

    require("stage=reader format=RGBA8 size=1080x2400")
    scene = require(r"stage=scene renderer=zink \(PowerVR Rogue GM9446\) mesa=22\.1\.7 "
                    r"depth=(16|24|32) triangles=49200")
    poses, ns = [], []
    for frame in range(61):
        if frame % 15 == 0:
            pose = require(rf"stage=pose frame={frame} center=([0-9a-f]{{8}}) border=([0-9a-f]{{8}}) "
                           r"warm=(\d{1,6}) title=(\d{1,6}) alpha_errors=0")
            if not (30000 <= int(pose[3]) <= 600 * 600 and 3000 <= int(pose[4]) <= 1080 * 600):
                raise RuntimeError("Unexpected rose or title coverage")
            poses.append({"center": pose[1], "border": pose[2], "warm": int(pose[3]), "title": int(pose[4])})
        if frame:
            ns.append(int(require(rf"stage=ready frame={frame} ns=([1-9][0-9]{{0,10}})")[1]))
    if (len({p["center"] for p in poses}) != 4 or len({(p["border"], p["title"]) for p in poses}) != 1
            or poses[0] != poses[-1]):
        raise RuntimeError("Motion, repeatability or fixed dial check failed")
    summary = require(r"stage=delivery first_us=([1-9]\d{0,7}) buffers=([2-8]) sync_files=(\d{1,2}) stride=(\d{4,5})")
    controls = {}
    for mode in ("never", "always", "recreated", "moving"):
        if mode == "recreated":
            require("stage=reader format=RGBA8 size=1080x2400")
        probe = require(rf"stage=control mode={mode} center=([0-9a-f]{{8}}) border=([0-9a-f]{{8}}) "
                        r"warm=(\d{1,6}) alpha_errors=0")
        if probe[2] != poses[0]["border"]:
            raise RuntimeError("Static dial changed during depth control")
        controls[mode] = {"center": probe[1], "warm": int(probe[3])}
    if (len({c["center"] for c in controls.values()}) != 4 or controls["never"]["warm"] or
            not 30000 <= controls["moving"]["warm"] <= 360000 or
            not 30000 <= controls["always"]["warm"] <= 360000 or
            any(controls["recreated"][k] != poses[0][k] for k in ("center", "warm"))):
        raise RuntimeError("Depth or window recreation control failed")
    cadence = require(r"stage=cadence hz=30 moving=90 cold_ns=(\d{1,11}),(\d{1,11}) p50_ns=(\d{1,11}) "
                      r"p95_ns=(\d{1,11}) max_ns=(\d{1,11}) late=(\d{1,2}) skipped=(\d{1,4})")
    a, b, median, high, maximum, late, skipped = map(int, cadence.groups())
    if (min(a, b, median) < 1 or not median <= high <= maximum or late > 90 or skipped < late or
            (maximum >= 33_333_333) != (late > 0) or (skipped and not late)):
        raise RuntimeError("Invalid cadence")
    clock = {"cold_ns": [a, b], "p50_ns": median, "p95_ns": high, "max_ns": maximum,
             "moving": 90, "hz": 30, "late": late, "skipped": skipped}
    require("result=gm9446_preview_ok")
    if int(summary[3]) > 61 or not 1080 <= int(summary[4]) <= 65536 or next(lines, None) is not None:
        raise RuntimeError("Invalid delivery report")
    return {"depth": int(scene[1]), "poses": poses, "controls": controls, "cadence": clock,
            "ready_ns": ns, "first_us": int(summary[1]),
            "buffers": int(summary[2]), "sync_files": int(summary[3]), "stride": int(summary[4])}


def check_png(data, pose):
    """Accept only the bounded, three-chunk output of this demo and recheck its two regions."""
    if not 57 < len(data) <= 11_000_000 or data[:8] != b"\x89PNG\r\n\x1a\n":
        raise RuntimeError("Invalid preview file")
    pos = 8
    for name in (b"IHDR", b"IDAT", b"IEND"):
        if pos + 12 > len(data):
            raise RuntimeError("Truncated preview file")
        length = int.from_bytes(data[pos:pos + 4], "big")
        end = pos + 8 + length
        if (end + 4 > len(data) or data[pos + 4:pos + 8] != name or
                zlib.crc32(data[pos + 4:end]) != int.from_bytes(data[end:end + 4], "big")):
            raise RuntimeError("Invalid PNG chunk")
        content = data[pos + 8:end]
        if name == b"IHDR" and content != struct.pack(">2I5B", 1080, 2400, 8, 6, 0, 0, 0):
            raise RuntimeError("Unexpected PNG format")
        if name == b"IDAT":
            image = content
        if name == b"IEND" and (length or end + 4 != len(data)):
            raise RuntimeError("Unexpected trailing PNG data")
        pos = end + 4
    expected = 2400 * 4321
    stream = zlib.decompressobj()
    try:
        pixels = stream.decompress(image, expected + 1)
    except zlib.error:
        raise RuntimeError("Corrupt preview stream") from None
    if len(pixels) != expected or not stream.eof or stream.unused_data:
        raise RuntimeError("Unexpected preview stream length")
    center = border = 0
    for y in range(2400):
        if pixels[y * 4321] != 1:
            raise RuntimeError("Unexpected PNG predictor")
        row = bytearray(pixels[y * 4321 + 1:(y + 1) * 4321])
        for i in range(4, 4320):
            row[i] = (row[i] + row[i - 4]) & 255
        if row[3::4] != b"\xff" * 1080:
            raise RuntimeError("Unexpected transparency")
        if 900 <= y < 1500:
            center = zlib.crc32(row[240 * 4:840 * 4], center)
        if y < 600 or y >= 1800:
            border = zlib.crc32(row, border)
    if f"{center:08x}" != pose["center"] or f"{border:08x}" != pose["border"]:
        raise RuntimeError("PNG does not match first pose")


def retrieve(adb, shell, serial, path, pose):
    size = shell("toybox", "stat", "-c", "%s", path)[1]
    if not re.fullmatch(r"\d{1,8}", size) or not 57 < int(size) <= 11_000_000:
        raise RuntimeError("Unexpected preview size")
    digest = shell("toybox", "sha256sum", path)[1].split()
    with tempfile.TemporaryDirectory() as folder:
        target = Path(folder) / "frame.png"
        adb("-s", serial, "pull", path, str(target), seconds=30)
        data = target.read_bytes()
    if not digest or hashlib.sha256(data).hexdigest() != digest[0] or len(data) != int(size):
        raise RuntimeError("Preview transfer mismatch")
    check_png(data, pose)
    return data


def expand(run):
    """Interleave compact timing series with their matching pose records."""
    if run.get("exit") != 0 or run.get("removed") is not True or len(run["ready_ns"]) != 60:
        raise RuntimeError("Incomplete physical run")
    rows = run["events"][:3]
    for frame, ns in enumerate(run["ready_ns"], 1):
        if not frame % 15:
            rows.append(run["events"][2 + frame // 15])
        rows.append(f"stage=ready frame={frame} ns={ns}")
    return "\n".join(rows + run["events"][7:])


def summarize(data):
    if (data["platform"] != "CPH2205_11_F.72" or data["size"] != [1080, 2400] or
            data["window"] != "AImageReader" or data["depth_bits"] != 24 or
            data["triangles"] != 49200 or data["renderer"] != "zink (PowerVR Rogue GM9446)"):
        raise RuntimeError("Unexpected scene or platform")
    rows = []
    for group in data["groups"]:
        runs = group["runs"]
        if (len(runs) != 4 or [r["capture"] for r in runs] != [True, False, False, False] or
                any(not re.fullmatch("[0-9a-f]{64}", group[k]) for k in ("payload_sha256", "png_sha256"))):
            raise RuntimeError("Unexpected run group")
        timings = []
        for run in runs:
            text = expand(run)
            if group["revision"] == "clock":
                parse(text, run["exit"])
            elif not text.endswith("\nresult=gm9446_preview_ok"):
                raise RuntimeError("Incomplete historical record")
            if any(type(n) is not int or n <= 0 for n in run["ready_ns"]):
                raise RuntimeError("Invalid time")
            timings.extend(run["ready_ns"])
        timings.sort()
        rows.append((group["revision"], timings[119], timings[227], timings[-1],
                     sum(n <= 16_666_666 for n in timings), sum(n <= 33_333_333 for n in timings)))
    return rows


if __name__ == "__main__":
    import argparse
    import json

    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("data", type=Path)
    cli.add_argument("--png", type=Path, help="verify the final first frame against the physical record")
    args = cli.parse_args()
    record = json.loads(args.data.read_text(encoding="utf-8"))
    print("revision     median_ms   p95_ms    max_ms    <=16.67   <=33.33   (per 240)")
    for row in summarize(record):
        name, mid, high, worst, fast, normal = row
        print(f"{name:12} {mid/1e6:9.3f} {high/1e6:8.3f} {worst/1e6:9.3f} {fast:9d} {normal:9d}")
    group = next(g for g in record["groups"] if g["revision"] == "clock")
    for index, item in enumerate(group["runs"], 1):
        report = parse(expand(item), item["exit"])
        c = report["cadence"]
        print(f"30 Hz run={index} frames={c['moving']} max_ms={c['max_ns']/1e6:.3f} "
              f"late={c['late']} skipped={c['skipped']}")
    if args.png:
        contents = args.png.read_bytes()
        if group["png_sha256"] != hashlib.sha256(contents).hexdigest():
            raise SystemExit("PNG differs from this revision")
        check_png(contents, parse(expand(group["runs"][0]), 0)["poses"][0])
        print("PNG checks passed")
