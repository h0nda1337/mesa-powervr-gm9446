#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build a standalone Vulkan reference using only a local Linux NDK."""
import argparse
import re
import struct
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def build(ndk, output, host=False):
    tools = ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin"
    shader = ndk / "shader-tools/linux-x86_64"
    if "Pkg.Revision = 27.3.13750724" not in (ndk / "source.properties").read_text():
        raise SystemExit("Use NDK r27d")
    if output.exists() or not output.parent.is_dir():
        raise SystemExit("Choose a new output name in an existing directory")
    if not host and output.name != "rose-vk":
        raise SystemExit("Use rose-vk for the Android binary")
    if host and output.name == "rose-vk":
        raise SystemExit("Give the CPU reference a separate name")
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        declarations = []
        for stage in ("vert", "frag"):
            binary = tmp / f"{stage}.spv"
            subprocess.run([shader / "glslc", "--target-env=vulkan1.1", "-O", "-o", binary,
                            ROOT / f"demo/check.{stage}"], check=True)
            subprocess.run([shader / "spirv-val", "--target-env", "vulkan1.1", binary], check=True)
            words = [f"0x{v:08x}u" for v, in struct.iter_unpack("<I", binary.read_bytes())]
            declarations.append(f"static const uint32_t check_{stage}[] = {{" + ",".join(words) + "};")
        (tmp / "check_spirv.h").write_text("\n".join(declarations) + "\n")
        cc = ["cc", "-DROSE_CPU_REFERENCE"] if host else [tools / "aarch64-linux-android31-clang"]
        built = tmp / output.name
        subprocess.run([*cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-I", tmp,
                        ROOT / "demo/rose_vk.c", "-o", built, "-lvulkan", "-lz"], check=True)
        if not host:
            subprocess.run([tools / "llvm-strip", "--strip-unneeded", built], check=True)
            entries = subprocess.check_output([tools / "llvm-readelf", "-d", built], text=True)
            deps = set(re.findall(r"Shared library: \[([^\]]+)\]", entries))
            if (not {"libvulkan.so", "libz.so"} <= deps or
                    deps - {"libvulkan.so", "libz.so", "libc.so", "libdl.so", "libm.so"}):
                raise SystemExit("Unexpected Vulkan executable dependencies")
        with output.open("xb") as stream:
            stream.write(built.read_bytes())
        output.chmod(0o755)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("ndk", type=Path)
    cli.add_argument("output", type=Path)
    cli.add_argument("--host-cpu", action="store_true", help="Linux software reference only")
    args = cli.parse_args()
    build(args.ndk.resolve(), args.output.resolve(), args.host_cpu)
