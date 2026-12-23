# SPDX-License-Identifier: MIT
"""Independently replay the GM9446 Vulkan, Zink and stock GLES measurements."""
import argparse
from functools import lru_cache
import json
from pathlib import Path
import re
import zlib


@lru_cache(maxsize=17, typed=True)
def reference(frame):
    if type(frame) is not int or not 0 <= frame <= 16:
        raise ValueError("Unexpected frame")
    clear = bytes.fromhex("030100ff")
    if frame == 16:
        return 0, 0, zlib.crc32(clear * 65536)
    # The scissor is symmetric. Mirroring preserves its extent and y.
    # Only the x term in the palette index can change when reflected.
    h = 256 - 2 * ((frame * 3) % 16)

    def stripe(x):
        return ((x + 5 * frame) % 128) // 32

    changed = sum(stripe(x) != stripe(255 - x) for x in range(frame, 256 - frame))
    # Generate four possible active rows once. Only two bits change with y.
    palette = [bytes.fromhex(c) for c in ("461a0bff", "803219ff", "e97839ff", "f2e6dfff")]
    patterns = [clear * frame + b"".join(palette[stripe(x) ^ index]
                                         for x in range(frame, 256 - frame)) + clear * frame
                for index in range(4)]
    top = (256 - h) // 2
    crc = zlib.crc32(clear * (256 * top))
    for y in range(top, 256 - top):
        index = ((y + frame * 3) % 64) // 16 ^ (frame % 4)
        crc = zlib.crc32(patterns[index], crc)
    crc = zlib.crc32(clear * (256 * top), crc)
    return h * (256 - 2 * frame), h * changed, crc


def expected(frame, query):
    count, wrong, crc = reference(frame)
    samples = f"samples={count} " if query else ""
    return (f"stage=draw frame={frame} {samples}expected={count} pixels=65536 "
            f"mismatches=0 mirrored={wrong} crc={crc:08x}")


def complete(output, status, cpu=False):
    if status != 0:
        return False
    rows = [s for s in output.splitlines() if s.startswith(("stage=", "result="))]
    if len(rows) != 20:
        return False
    if cpu:
        match = re.fullmatch(r"stage=device reference=cpu api=(\d{7,9})", rows[0])
        if not match or int(match[1]) < 4198400:
            return False
    elif rows[0] != ("stage=device name=GM9446 type=integrated vendor=0x1010 id=0x24208504 "
                     "api=4198531 driver=5776728"):
        return False
    if not re.fullmatch("stage=targets rgba8=256x256 coherent=[01] precise=1", rows[1]):
        return False
    for i in range(17):
        if rows[2 + i] != expected(i, True):
            return False
    return rows[-1] == ("result=cpu_reference_ok" if cpu else "result=gm9446_vulkan_ok")


def complete_window(output, status, stock):
    if status != 0:
        return False
    rows = [s for s in output.splitlines() if s.startswith(("stage=", "result="))]
    target = ("stock renderer=PowerVR Rogue GM9446" if stock else
              "zink renderer=zink (PowerVR Rogue GM9446)")
    if (len(rows) != 21 or rows[0] != "stage=reader format=RGBA8 size=256x256" or
            rows[1] != "stage=pattern driver=" + target):
        return False
    for i in range(17):
        if rows[2 + i] != expected(i, False):
            return False
    queue = re.fullmatch(r"stage=queue buffers=([6-8]) sync_files=(\d{1,2}) stride=(\d{3,5})", rows[-2])
    return bool(queue and int(queue[2]) <= 17 and 256 <= int(queue[3]) <= 65536
                and rows[-1] == "result=gm9446_pattern_ok")


def transcript(run):
    if type(run["exit"]) is not int or run["exit"] != 0:
        raise ValueError("Unsuccessful process")
    events = run["events"]
    if not isinstance(events, list) or any(
            not isinstance(line, str) or not re.fullmatch(r"(?:stage|result)=[\w =()]+", line, re.ASCII)
            for line in events):
        raise ValueError("Expected normalized event lines")
    return "\n".join(events)


def verify(data):
    """Verify the frozen F.72 experiment. Controls are kept outside its totals."""
    counts = {"vulkan": 3, "zink": 6, "stock": 6}
    if (data["schema"] != 1 or data["format"] != "RGBA8" or data["size"] != [256, 256] or
            data["build"] != "CPH2205_11_F.72" or set(data["groups"]) != set(counts)):
        raise ValueError("Unexpected comparison format")
    host = data["host"]
    if host["implementation"] != "Lavapipe" or not complete(transcript(host), 0, cpu=True):
        raise ValueError("Bad CPU reference")
    hashes = set()
    frames = 0
    for backend, count in counts.items():
        group = data["groups"][backend]
        digest = group["payload_sha256"]
        if not re.fullmatch("[0-9a-f]{64}", digest) or digest in hashes:
            raise ValueError("Missing or duplicate payload digest")
        hashes.add(digest)
        runs = group["attempts"]
        if not isinstance(runs, list) or len(runs) != count:
            raise ValueError(f"Incomplete sample for {backend}")
        for index, run in enumerate(runs, 1):
            output = transcript(run)
            ok = (complete(output, 0) if backend == "vulkan" else
                  complete_window(output, 0, stock=backend == "stock"))
            if not ok or run["removed"] is not True:
                raise ValueError(f"Invalid measurements or cleanup in {backend} run {index}")
            frames += 17
    samples = sum(reference(i)[0] for i in range(17))
    return dict(processes=sum(counts.values()), frames=frames, pixels=frames * 65536,
                vulkan_samples=samples * counts["vulkan"], reference_frames=17)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("results", type=Path)
    args = parser.parse_args()
    try:
        summary = verify(json.loads(args.results.read_text(encoding="utf-8")))
    except (ValueError, OSError, KeyError, TypeError) as exc:
        parser.error(str(exc))
    print(json.dumps(summary, sort_keys=True))
