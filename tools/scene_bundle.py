#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the headless scene using the exact NativeActivity renderer and Mesa libraries."""
import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

from egl_bundle import INPUTS, PUBLIC, ROOT

LIBS = {("lib" + k if k == "zink_dri.so" else k): v for k, v in INPUTS.items()}
PANEL = "librose_panel.so"
PREVIEW = "rose-preview"


def bundle(ndk, build, output):
    tools = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    src = ROOT / "scene"
    cc = [tools / "aarch64-linux-android31-clang", "-std=gnu11", "-O2",
          "-fPIC", "-ffunction-sections", "-fdata-sections"]
    strict = ["-Wall", "-Wextra", "-Werror"]
    common = ["-L" + str(output), "-lEGL_rose", "-lGLESv2_rose", "-landroid", "-lm",
              "-Wl,--gc-sections,-z,defs", "-Wl,-rpath,$ORIGIN"]
    output.mkdir(parents=True, exist_ok=False)
    for name, relative in LIBS.items():
        shutil.copyfile(build / relative, output / name)
    glue = ndk / "sources/android/native_app_glue"
    with tempfile.TemporaryDirectory() as temp:
        obj = Path(temp) / "glue.o"
        subprocess.run([*cc, "-c", glue / "android_native_app_glue.c", "-o", obj], check=True)
        subprocess.run([*cc, *strict, "-I" + str(glue), src / "rose_scene.c",
                        src / "android_main.c", obj, "-shared", "-o", output / PANEL,
                        "-Wl,-u,ANativeActivity_onCreate,-soname," + PANEL,
                        *common, "-ldl", "-llog"], check=True)
    # Link the demo against the activity binary. No second copy of the renderer.
    subprocess.run([*cc, *strict, src / "rose_preview.c", "-o", output / PREVIEW,
                    "-lrose_panel", *common, "-lmediandk", "-lz"], check=True)
    for path in sorted(output.iterdir()):
        name = path.name
        subprocess.run([tools / "llvm-strip", "--strip-unneeded", path], check=True)
        info = subprocess.check_output([tools / "llvm-readelf", "-d", path], text=True)
        deps = set(re.findall(r"Shared library: \[([^\]]+)\]", info))
        unknown = deps - LIBS.keys() - PUBLIC - {"libandroid.so", "libmediandk.so"}
        if name == PREVIEW:
            unknown.discard(PANEL)
        if not deps or unknown:
            raise SystemExit(f"Unexpected dependencies for {name}: {sorted(unknown)}")
        if name == "libzink_dri.so" and "libvulkan.so" not in deps:
            raise SystemExit("Missing Vulkan loader")
        if name in (PREVIEW, PANEL) and not {"libEGL_rose.so", "libGLESv2_rose.so", "libandroid.so"} <= deps:
            raise SystemExit("Not linked to the private Mesa libraries or Android")
        if name == PREVIEW and not {PANEL, "libz.so", "libmediandk.so"} <= deps:
            raise SystemExit("Missing scene, zlib or Android image reader")
        if name == PANEL:
            exports = subprocess.check_output([tools / "llvm-nm", "-D", "--defined-only", path], text=True)
            if " T ANativeActivity_onCreate\n" not in exports or "libmediandk.so" in deps:
                raise SystemExit("Invalid NativeActivity linkage")
        print(f"{name} | {', '.join(sorted(deps))}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ndk", type=Path)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    bundle(args.ndk.resolve(), args.build.resolve(), args.output.resolve())
