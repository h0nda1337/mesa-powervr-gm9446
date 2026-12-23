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


def bundle(ndk, build, output, window=False, pace=False):
    tools = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    window = window or pace
    output.mkdir(parents=True, exist_ok=False)
    for name, relative in INPUTS.items():
        shutil.copyfile(build / relative, output / name)
    program = output / ("rose-pace" if pace else "rose-window" if window else "rose-egl")
    extra = ["-DROSE_ANDROID_WINDOW", "-lmediandk", "-landroid"] if window else []
    public = PUBLIC | ({"libandroid.so", "libmediandk.so"} if window else set())
    cc = [tools / "aarch64-linux-android31-clang", "-std=gnu11", "-O2",
          "-Wall", "-Wextra", "-Werror", ROOT / ("demo/rose_pace.c" if pace else "demo/rose_egl.c")]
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
    if pace:
        # Separate ELF and directory. No DRI module, rpath or private aliases.
        control = output.with_name("rose-pace-stock")
        if control.exists():
            raise SystemExit("Use a fresh output directory for the stock control")
        subprocess.run([*cc, "-DROSE_SYSTEM_GLES", "-o", control, "-lEGL", "-lGLESv2",
                        "-lmediandk", "-landroid"], check=True)
        subprocess.run([tools / "llvm-strip", "--strip-unneeded", control], check=True)
        info = subprocess.check_output([tools / "llvm-readelf", "-d", control], text=True)
        deps = set(re.findall(r"Shared library: \[([^\]]+)\]", info))
        system = {"libEGL.so", "libGLESv2.so", "libmediandk.so", "libandroid.so"}
        if not system <= deps or deps - system - {"libc.so", "libm.so", "libdl.so"}:
            raise SystemExit(f"Stock control dependencies: {sorted(deps)}")
        print(f"{control.name} | {', '.join(sorted(deps))}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ndk", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    variant = parser.add_mutually_exclusive_group()
    variant.add_argument("--window", action="store_true")
    variant.add_argument("--pace", action="store_true")
    args = parser.parse_args()
    bundle(args.ndk.resolve(), args.build.resolve(), args.output.resolve(), args.window, args.pace)
