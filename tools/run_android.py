#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run one local Mesa demo on a single authorized stock CPH2205."""
import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

import pace
import preview
import sustain
import vulkan_check


def adb(*args, check=True, seconds=12):
    try:
        r = subprocess.run(["adb", *args], capture_output=True, timeout=seconds)
    except (OSError, subprocess.TimeoutExpired):
        raise RuntimeError("ADB unavailable or timed out") from None
    if check and r.returncode:
        raise RuntimeError("ADB command failed")
    return r.returncode, r.stdout.decode(errors="replace").strip(), r.stderr.decode(errors="replace").strip()


def single_stock_device():
    lines = adb("devices")[1].splitlines()
    devices = [line.split() for line in lines[1:] if line.strip()]
    if len(devices) != 1 or len(devices[0]) != 2 or devices[0][1] != "device":
        raise RuntimeError("Expected exactly one authorized Android device")
    serial = devices[0][0]
    if ":" in serial or serial.startswith("emulator-") or adb("-d", "get-serialno")[1] != serial:
        raise RuntimeError("Use the physical USB connection")

    def shell(*args, **opts):
        return adb("-s", serial, "shell", "-T", *args, **opts)

    expected = {"ro.product.model": "CPH2205", "ro.build.display.id": "CPH2205_11_F.72",
                "ro.product.cpu.abi": "arm64-v8a", "sys.boot_completed": "1"}
    for prop, value in expected.items():
        if shell("getprop", prop)[1] != value:
            raise RuntimeError("Wrong device, OS or boot state. Stopping before transfer.")
    return serial, shell


def payload(binary):
    egl = binary.is_dir()
    if egl:
        demos = ("rose-egl", "rose-window", "rose-pace", "rose-bridge", "rose-preview", "rose-pattern")
        programs = [p for p in demos if (binary / p).is_file()]
        if len(programs) != 1:
            raise RuntimeError("Expected exactly one EGL demo in the directory")
        driver = "libzink_dri.so" if programs[0] == "rose-preview" else "zink_dri.so"
        names = (programs[0], "libglapi.so", "libEGL_rose.so", "libGLESv2_rose.so", driver)
        if programs[0] == "rose-bridge":
            names += ("rose-consumer",)
        if programs[0] == "rose-preview":
            names += ("librose_panel.so",)
        sources = {name: binary / name for name in names}
    elif binary.name in ("rose-pace-stock", "rose-pattern-stock", "rose-vk"):
        sources = {binary.name: binary}
    else:
        sources = {"rose-zink": binary}
    hashes = {}
    for name, path in sources.items():
        buf = path.read_bytes()
        if buf[:6] != b"\x7fELF\x02\x01" or buf[16:20] != b"\x03\x00\xb7\x00":
            raise RuntimeError("Expected arm64 ELF for " + name)
        if name in ("rose-zink", "rose-vk", "zink_dri.so", "libzink_dri.so") and b"libvulkan.so\0" not in buf:
            raise RuntimeError("Missing Vulkan loader")
        if name == "rose-vk":
            required = (b"gm9446_vulkan_ok", b"libz.so\0", b"vkCmdDraw\0", b"vkCmdCopyImageToBuffer\0",
                        b"vkGetQueryPoolResults\0", b"PowerVR Rogue GM9446")
            if (not all(label in buf for label in required) or
                    any(label in buf for label in (b"cpu_reference_ok", b"libEGL", b"libGLES"))):
                raise RuntimeError("Expected the direct Android Vulkan test")
        if name == "rose-zink" and b"gm9446_zink_readback_ok" not in buf:
            raise RuntimeError("Wrong executable")
        if name == "rose-egl" and b"gm9446_egl_gles_ok" not in buf:
            raise RuntimeError("Wrong executable")
        if name == "rose-window" and (b"gm9446_window_ok" not in buf or b"libmediandk.so\0" not in buf):
            raise RuntimeError("Wrong Android window executable")
        if name == "librose_panel.so":
            required = (b"ANativeActivity_onCreate\0", b"rose_present\0", b"libandroid.so\0",
                        b"libEGL_rose.so\0", b"libGLESv2_rose.so\0", b"zink (PowerVR Rogue GM9446)")
            if not all(label in buf for label in required) or b"libmediandk.so\0" in buf:
                raise RuntimeError("Wrong native scene library")
        if name == "rose-preview" and (b"librose_panel.so\0" not in buf or b"libz.so\0" not in buf):
            raise RuntimeError("Preview must use the app renderer and zlib")
        if name in ("rose-pattern", "rose-pattern-stock") and b"libz.so\0" not in buf:
            raise RuntimeError("Expected zlib for the image checksum")
        if name in ("rose-pace", "rose-pace-stock", "rose-bridge", "rose-consumer", "rose-preview",
                    "rose-pattern", "rose-pattern-stock"):
            marker = {"rose-pattern": b"gm9446_pattern_ok", "rose-pattern-stock": b"gm9446_pattern_ok",
                      "rose-preview": b"gm9446_preview_ok", "rose-bridge": b"gm9446_bridge_ok",
                      "rose-consumer": b"gm9446_consumer_ok"}.get(name, b"gm9446_pace_ok")
            if (marker not in buf or b"libmediandk.so\0" not in buf or
                    b"libandroid.so\0" not in buf):
                raise RuntimeError("Wrong Android test executable")
            direct = name in ("rose-pace-stock", "rose-pattern-stock", "rose-consumer")
            for library in (b"libEGL", b"libGLESv2"):
                if ((library + b".so\0" in buf) != direct or
                        (library + b"_rose.so\0" in buf) == direct):
                    raise RuntimeError("Unexpected EGL or GLES backend")
        hashes[name] = hashlib.sha256(buf).hexdigest()
    if egl:
        lines = "".join(f"{hashes[k]}  {k}\n" for k in sorted(hashes))
        fingerprint = hashlib.sha256(lines.encode()).hexdigest()
    else:
        fingerprint = next(iter(hashes.values()))
    return sources, hashes, fingerprint


def complete_readback(egl, output, status, window=False):
    """Check the renderer, every frame and the exit code independently."""
    if status != 0:
        return False
    start = "stage=start frontend={} driver=zink mesa=22.1.7"
    renderer = "stage=context renderer=zink (PowerVR Rogue GM9446) version="
    if window:
        queue = [s for s in output.splitlines() if s.startswith("stage=queue ")]
        if not egl or len(queue) != 1:
            return False
        match = re.fullmatch(r"stage=queue buffers=[2-7] sync_files=[0-8] stride=(\d{4,5})", queue[0])
        if not match or int(match[1]) < 1080:
            return False
        expected = [start.format("egl"), "stage=egl version=1.5 vendor=Mesa Project",
                    "stage=reader format=RGBA8 size=1080x2400",
                    renderer + "OpenGL ES 2.0 Mesa 22.1.7",
                    "stage=draw shader=GLSL_ES_100 texture=RGBA8_2x2"]
        expected.extend(f"stage=window frame={i} pixels=2592000 mismatches=0" for i in range(8))
        expected.extend([queue[0], "result=gm9446_window_ok"])
    elif egl:
        expected = [start.format("egl"), "stage=egl version=1.5 vendor=Mesa Project",
                    renderer + "OpenGL ES 2.0 Mesa 22.1.7",
                    "stage=draw shader=GLSL_ES_100 texture=RGBA8_2x2"]
        expected.extend(f"stage=gles frame={i} pixels=4096 mismatches=0" for i in range(4))
        expected.append("result=gm9446_egl_gles_ok")
    else:
        expected = [start.format("osmesa"),
                    "stage=screen vendor=0x1010 device=0x24208504 name=zink (PowerVR Rogue GM9446)",
                    renderer + "2.1 Mesa 22.1.7"]
        expected.extend(f"stage=readback frame={i} pixels=4096 mismatches=0 max_delta=0 front_errors=0"
                        for i in range(2))
        expected.append("result=gm9446_zink_readback_ok")
    return [s for s in output.splitlines() if s.startswith(("stage=", "result="))] == expected


def complete_bridge(output, status):
    """Both processes must finish. Their initial messages can arrive in either order."""
    if status != 0:
        return False
    lines = [s for s in output.splitlines() if s.startswith(("stage=", "result="))]
    if len(lines) != 24 or set(lines[:4]) != {
        "stage=reader format=RGBA8 size=1080x2400",
        "stage=source size=1080x2400 usage=gpu_sampled",
        "stage=consumer renderer=PowerVR Rogue GM9446",
        "stage=producer renderer=zink (PowerVR Rogue GM9446)",
    }:
        return False
    frames = [f"stage=composite frame={i} shared_id_match=1 pixels=2592000 mismatches=0"
              for i in range(16)]
    if lines[4:20] != frames:
        return False
    sink = re.fullmatch(r"stage=sink buffers=([1-8]) sync_files=([0-9]{1,2}) stride=([0-9]{4,5})", lines[20])
    source = re.fullmatch(r"stage=handoff buffers=([0-9]{1,2}) sync_files=([0-9]{1,2}) child_ok=1", lines[22])
    return bool(sink and source and 1080 <= int(sink[3]) <= 65536 and
                2 <= int(source[1]) < 16 and int(source[2]) <= 16 and int(sink[2]) <= 16 and
                lines[21] == "result=gm9446_consumer_ok" and lines[23] == "result=gm9446_bridge_ok")


def run(binary, sha256, upload_first=False, trace_file=None, capture=None, sustain_file=None,
        endpoints=False):
    sources, hashes, fingerprint = payload(binary)
    if fingerprint != sha256:
        raise RuntimeError("Local SHA-256 mismatch")
    egl = binary.is_dir()
    timing = "rose-pace" in sources or "rose-pace-stock" in sources
    if (upload_first or trace_file is not None) and not timing:
        raise RuntimeError("Timing options require a rose-pace payload")
    if trace_file is not None and (trace_file.exists() or not trace_file.parent.is_dir()):
        raise RuntimeError("Use a new local trace file in an existing directory")
    if endpoints and sustain_file is None:
        raise RuntimeError("--endpoints needs --sustain")
    if sustain_file is not None and (capture is not None or "rose-preview" not in sources or
                                     sustain_file.exists() or not sustain_file.parent.is_dir() or
                                     sustain_file.suffix.lower() != ".json" or
                                     b"gm9446_sustain_ok" not in sources["rose-preview"].read_bytes() or
                                     (endpoints and b"--endpoints" not in sources["rose-preview"].read_bytes())):
        raise RuntimeError("Use --sustain with a current rose-preview, a new JSON path and no capture")
    if capture is not None and ("rose-preview" not in sources or capture.suffix.lower() != ".png"
                                or capture.exists() or not capture.parent.is_dir()):
        raise RuntimeError("Use --capture only with rose-preview and a new local PNG path")
    serial, shell = single_stock_device()
    folder = shell("toybox", "mktemp", "-d", "-p", "/data/local/tmp", "rose-zink.XXXXXXXX")[1]
    if not re.fullmatch(r"/data/local/tmp/rose-zink\.[a-zA-Z0-9]{6,12}", folder):
        raise RuntimeError("Unexpected temporary directory. Nothing uploaded.")
    window = "rose-window" in sources
    program = next(iter(sources))
    flags = ["--upload-first"] if upload_first else []
    paths = {name: folder + "/" + name for name in sources}
    if capture is not None:
        flags = ["--capture"]
        paths["frame.png"] = folder + "/frame.png"
    if sustain_file is not None:
        flags = ["--endpoints" if endpoints else "--sustain"]
    try:
        for name, source in sources.items():
            adb("-s", serial, "push", str(source), paths[name], seconds=60)
            sums = shell("toybox", "sha256sum", paths[name])[1].split()
            if not sums or sums[0] != hashes[name]:
                raise RuntimeError("On-device SHA-256 mismatch")
        executables = [paths[program]]
        if program == "rose-bridge":
            executables.append(paths["rose-consumer"])
        shell("chmod", "700", *executables)
        print("stock=CPH2205_11_F.72 sha256=" + sha256, flush=True)
        env = ["env", "LD_LIBRARY_PATH=" + folder] if egl else []
        limit = 75 if sustain_file is not None else 45
        rc, out, err = shell("toybox", "timeout", "-k", "3", str(limit), *env, paths[program], *flags,
                             seconds=limit+15, check=False)
        if sustain_file is not None:
            print("\n".join(s for s in out.splitlines() if s.startswith(("stage=sustain ", "result="))))
        elif timing:
            print("\n".join(s for s in out.splitlines() if s.startswith(("stage=", "result="))))
        else:
            print(out)
        if err:
            print(err, file=sys.stderr)
        if rc >= 0xffffff80:  # Older Windows adb sign-extends shell exit bytes.
            rc &= 255
        print(f"process_exit={rc}")
        if timing:
            if rc:
                raise RuntimeError("Timing process failed")
            try:
                trace = pace.parse(out, "zink" if egl else "stock", upload_first)
            except ValueError as exc:
                raise RuntimeError(str(exc)) from None
            trace["sha256"] = fingerprint
            pace.report([trace])
        elif program in ("rose-pattern", "rose-pattern-stock"):
            if not vulkan_check.complete_window(out, rc, stock=not egl):
                raise RuntimeError("Incomplete pattern or unexpected EGL backend")
        elif program == "rose-vk":
            if not vulkan_check.complete(out, rc):
                raise RuntimeError("Incomplete Vulkan rendering or sample counts")
        elif program == "rose-bridge":
            if not complete_bridge(out, rc):
                raise RuntimeError("Incomplete hardware buffer handoff")
        elif sustain_file is not None:
            trace = sustain.parse(out, rc, endpoints)
            trace.update(build="CPH2205_11_F.72", sha256=fingerprint, exit=rc)
            sustain.report(trace)
        elif program == "rose-preview":
            report = preview.parse(out, rc)
            if capture is not None:
                image = preview.retrieve(adb, shell, serial, paths["frame.png"], report["poses"][0])
        elif not complete_readback(egl, out, rc, window):
            raise RuntimeError("No complete GM9446 readback")
    finally:
        try:
            shell("rm", "-f", *paths.values())
            shell("rmdir", folder)
            if shell("test", "!", "-e", folder, check=False)[0] != 0:
                raise RuntimeError("Directory still present")
        except RuntimeError:
            raise RuntimeError("Could not confirm cleanup of " + folder) from None
        print("temporary_directory_removed=yes")
    if capture is not None:
        with capture.open("xb") as fp:
            fp.write(image)
        print("preview_sha256=" + hashlib.sha256(image).hexdigest())
    if sustain_file is not None:
        trace["removed"] = True
        sustain.replay(trace)
        trace_file = sustain_file
    if trace_file is not None:
        with trace_file.open("x", encoding="utf-8", newline="\n") as fp:
            json.dump(trace, fp, separators=(",", ":"))
            fp.write("\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path, help="trusted standalone test or private EGL demo directory")
    parser.add_argument("--upload-first", action="store_true", help="reverse the two rose-pace phases")
    parser.add_argument("--trace", type=Path, help="new local file for a verified rose-pace timing trace")
    parser.add_argument("--capture", type=Path, help="new PNG from rose-preview's own off-display buffer")
    parser.add_argument("--sustain", type=Path, help="45 s off-display scene and a new JSON trace")
    parser.add_argument("--endpoints", action="store_true", help="omit intermediate readbacks with --sustain")
    parser.add_argument("--sha256", help="expected digest of your own build")
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--digest", action="store_true", help="print digest locally without ADB")
    action.add_argument("--run-on-stock", action="store_true",
                        help="copy, run and remove the demo on stock ColorOS F.72")
    args = parser.parse_args()
    try:
        if args.digest:
            if args.upload_first or args.trace or args.capture or args.sustain or args.endpoints:
                parser.error("timing and preview options require --run-on-stock")
            print(payload(args.binary.resolve())[2])
        elif not args.sha256:
            parser.error("--sha256 is required for --run-on-stock")
        else:
            run(args.binary.resolve(), args.sha256.lower(), args.upload_first, args.trace, args.capture,
                args.sustain, args.endpoints)
    except (OSError, RuntimeError) as e:
        parser.exit(1, f"{e}\n")
