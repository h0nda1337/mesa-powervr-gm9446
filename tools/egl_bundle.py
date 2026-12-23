#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Assemble the private Mesa EGL demos and the isolated system GLES control."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]
INPUTS = {
    "libglapi.so": "src/mapi/shared-glapi/libglapi.so",
    "libEGL_rose.so": "src/egl/libEGL_rose.so",
    "libGLESv2_rose.so": "src/mapi/es2api/libGLESv2_rose.so",
    "zink_dri.so": "src/gallium/targets/dri/libgallium_dri.so",
}
PUBLIC = {"libc.so", "libdl.so", "libm.so", "liblog.so", "libz.so", "libvulkan.so"}


def bundle(ndk, build, output, mode="egl"):
    tools = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    window = mode != "egl"
    unit = {"egl": "rose_egl.c", "window": "rose_egl.c",
            "pace": "rose_pace.c", "bridge": "rose_bridge.c", "pattern": "rose_pattern.c"}[mode]
    output.mkdir(parents=True, exist_ok=False)
    for name, relative in INPUTS.items():
        shutil.copyfile(build / relative, output / name)
    program = output / ("rose-" + mode)
    extra = ["-DROSE_ANDROID_WINDOW", "-lmediandk", "-landroid"] if window else []
    if mode == "pattern":
        extra.append("-lz")
    public = PUBLIC | ({"libandroid.so", "libmediandk.so"} if window else set())
    cc = [tools / "aarch64-linux-android31-clang", "-std=gnu11", "-O2",
          "-Wall", "-Wextra", "-Werror", ROOT / "demo" / unit]
    subprocess.run([*cc, "-o", program, "-L" + str(output), "-lEGL_rose", "-lGLESv2_rose",
                    *extra, "-Wl,-rpath,$ORIGIN"], check=True)
    for name in [*INPUTS, program.name]:
        path = output / name
        subprocess.run([tools / "llvm-strip", "--strip-unneeded", path], check=True)
        info = subprocess.check_output([tools / "llvm-readelf", "-d", path], text=True)
        deps = set(re.findall(r"Shared library: \[([^\]]+)\]", info))
        unknown = deps - public - INPUTS.keys()
        if not deps or unknown:
            raise SystemExit(f"Unexpected dependencies for {name}: {sorted(unknown)}")
        if name == "zink_dri.so" and "libvulkan.so" not in deps:
            raise SystemExit("Missing Vulkan loader")
        if name == program.name and not {"libEGL_rose.so", "libGLESv2_rose.so"} <= deps:
            raise SystemExit("Not linked to the private Mesa libraries")
        if window and name == program.name and not {"libmediandk.so", "libandroid.so"} <= deps:
            raise SystemExit("Missing Android image reader APIs")
        print(f"{name} | {', '.join(sorted(deps))}")
    if mode in ("pace", "bridge", "pattern"):
        # Separate ELF. The control and consumer use only the system libraries.
        paired = mode != "bridge"
        control = output.with_name(f"rose-{mode}-stock") if paired else output / "rose-consumer"
        macro = "-DROSE_SYSTEM_GLES" if paired else "-DROSE_CONSUMER"
        if control.exists():
            raise SystemExit("Use a fresh output directory for the stock control")
        subprocess.run([*cc, macro, "-o", control, "-lEGL", "-lGLESv2",
                        "-lmediandk", "-landroid", *(["-lz"] if mode == "pattern" else [])], check=True)
        subprocess.run([tools / "llvm-strip", "--strip-unneeded", control], check=True)
        info = subprocess.check_output([tools / "llvm-readelf", "-d", control], text=True)
        deps = set(re.findall(r"Shared library: \[([^\]]+)\]", info))
        system = {"libEGL.so", "libGLESv2.so", "libmediandk.so", "libandroid.so"}
        if mode == "pattern":
            system.add("libz.so")
        if not system <= deps or deps - system - {"libc.so", "libm.so", "libdl.so"}:
            raise SystemExit(f"Stock control dependencies: {sorted(deps)}")
        print(f"{control.name} | {', '.join(sorted(deps))}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ndk", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    variant = parser.add_mutually_exclusive_group()
    for mode in ("window", "pace", "bridge", "pattern"):
        variant.add_argument("--" + mode, dest="mode", action="store_const", const=mode)
    parser.set_defaults(mode="egl")
    args = parser.parse_args()
    bundle(args.ndk.resolve(), args.build.resolve(), args.output.resolve(), args.mode)
