#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Write an isolated Meson cross file for the Android arm64 lab."""
import argparse
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("ndk", type=Path)
parser.add_argument("prefix", type=Path, help="private libdrm installation")
parser.add_argument("--api", type=int, choices=(31, 34), default=31)
args = parser.parse_args()

toolbin = args.ndk.resolve() / "toolchains/llvm/prebuilt/linux-x86_64/bin"
target = f"aarch64-linux-android{args.api}-clang"
for name in (target, target + "++", "llvm-ar", "llvm-strip"):
    if not (toolbin / name).is_file():
        parser.error(f"missing Android NDK tool: {toolbin / name}")
pcdir = args.prefix.resolve() / "lib/pkgconfig"
for path in (toolbin, pcdir):
    if any(ch in str(path) for ch in ("'", "\n", "\r")):
        parser.error("unsupported character in cross file path")

print(f"""[constants]
toolbin = '{toolbin}'
[binaries]
c = toolbin / '{target}'
cpp = [toolbin / '{target}++', '-fno-exceptions', '--start-no-unused-arguments', '-static-libstdc++', '--end-no-unused-arguments']
ar = toolbin / 'llvm-ar'
strip = toolbin / 'llvm-strip'
c_ld = 'lld'
cpp_ld = 'lld'
pkg-config = 'pkg-config'
[properties]
needs_exe_wrapper = true
pkg_config_libdir = '{pcdir}'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'""")
