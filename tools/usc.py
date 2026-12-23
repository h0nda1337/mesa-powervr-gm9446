#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile a standalone BloodRose vertex program to USC offline."""
import argparse
import os
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
TARGET_ID = (24 << 48) | (50 << 32) | (208 << 16) | 504


def compile_usc(source, host, out):
    usclib = source / "src/imagination/pco/usclib"
    imag = source / "src/imagination"
    includes = [source / "include", source / "src/compiler/libcl", usclib,
                imag, imag / "include", source / "src", host / "src/imagination"]
    out.mkdir(parents=True, exist_ok=True)
    spv = out / "rose.spv"
    header = out / "pco_uscgen_programs.h"
    c_path = out / "pco_uscgen_programs.c"
    subprocess.run([
        host / "src/compiler/clc/mesa_clc", "-o", spv, ROOT / "demo/rose.cl",
        "--", *["-I" + str(p) for p in includes], "-cl-std=cl2.0",
        "-D__OPENCL_VERSION__=200", "-DHAVE___BUILTIN_FFS", "-DHAVE___BUILTIN_CLZ",
        "-DNDEBUG",
    ], check=True)
    subprocess.run([
        host / "src/imagination/pco/uscgen/pco_clc",
        spv, header, c_path, "gm9446",
    ], env=dict(os.environ, PCO_DEBUG="no_pred_cf"), check=True)
    code = c_path.read_text()
    id_match = re.search(r"\[PCO_USCLIB_TARGET_GM9446\]\s*=\s*(0x[0-9a-fA-F]+)", code)
    binary = re.search(r"vs_bloodrose_0_gm9446\[(\d+)\]\s*=\s*\{([^}]+)\}", code)
    if not id_match or int(id_match[1], 16) != TARGET_ID or not binary:
        raise SystemExit("No GM9446-specific output in the generated source")
    words = re.findall(r"0x[0-9a-fA-F]+", binary[2])
    if len(words) != int(binary[1]) or not any(int(w, 16) for w in words):
        raise SystemExit("Invalid program array")
    print(f"vs_bloodrose | BVNC 0x{TARGET_ID:016x} | {len(words)} words including metadata")
    print(f"Offline compiler output only | {c_path}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="patched Mesa 26.3.3 tree")
    parser.add_argument("host", type=Path, help="native Meson build directory")
    parser.add_argument("output", type=Path, help="dedicated output directory")
    args = parser.parse_args()
    compile_usc(args.source.resolve(), args.host.resolve(), args.output.resolve())
