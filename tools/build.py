#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the BloodRose experiments in a new Linux directory. Never contacts a phone."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
CONFIG = ROOT / "config"
SOURCES = json.loads((CONFIG / "sources.json").read_text())


def digest(path):
    with path.open("rb") as fp:
        return hashlib.file_digest(fp, "sha256").hexdigest()


def obtain(entry, cache, fetch):
    archive = cache / (entry["archive"] + ".tar.xz")
    if not archive.exists():
        if not fetch:
            raise SystemExit(f"Missing {archive}. Populate the cache or use --fetch.")
        cache.mkdir(parents=True, exist_ok=True)
        print("Downloading", entry["url"], flush=True)
        with tempfile.TemporaryDirectory(dir=cache) as tmp:
            part = Path(tmp) / "download"
            with urllib.request.urlopen(entry["url"], timeout=120) as src, part.open("xb") as dst:
                shutil.copyfileobj(src, dst)
            if digest(part) != entry["sha256"]:
                raise SystemExit("Unexpected download digest for " + archive.name)
            part.rename(archive)
    if digest(archive) != entry["sha256"]:
        raise SystemExit("SHA-256 mismatch in cache for " + archive.name)
    return archive


def run(argv, cwd, env, **kwargs):
    print("+", shlex.join(map(str, argv)), flush=True)
    subprocess.run(argv, cwd=cwd, env=env, check=True, **kwargs)


def prepare(entry, archive, out, env):
    with tarfile.open(archive, "r:xz") as tf:
        tf.extractall(out, filter="data")
    tree = out / entry["archive"]
    for name in entry["patches"]:
        run(["git", "apply", "--whitespace=error", ROOT / "patches" / (name + ".patch")],
            tree, env)
    return tree


def build(args):
    out = args.out.resolve()
    cache = args.cache.resolve()
    ndk = args.ndk.resolve()
    if not (ndk / "source.properties").is_file() or (
            "Pkg.Revision = 27.3.13750724" not in (ndk / "source.properties").read_text()):
        raise SystemExit("Expected the extracted Linux Android NDK r27d")
    if args.jobs < 1 or (out.exists() and (not out.is_dir() or any(out.iterdir()))):
        raise SystemExit("Use a positive job count and a fresh, empty output directory")
    if cache == out or cache.is_relative_to(out):
        raise SystemExit("Keep the download cache outside the output directory")
    legacy = args.target in ("zink", "all")
    egl = args.target in ("egl", "all")
    pace = args.target in ("pace", "all")
    bridge = args.target in ("bridge", "all")
    scene = args.target in ("scene", "all")
    compare = args.target in ("compare", "all")
    window = args.target == "window" or pace or bridge or compare
    if args.baseline and args.target not in ("window", "pace"):
        raise SystemExit("--baseline only applies to the window and pace comparisons")
    pvr = args.target in ("pvr", "all")
    modern = args.target in ("zink-modern", "all")
    want = ["libdrm"] + (["legacy"] if legacy or egl or window or scene else [])
    if modern or pvr:
        want.append("mesa")
    archives = {k: obtain(SOURCES[k], cache, args.fetch) for k in want}
    out.mkdir(parents=True, exist_ok=True)
    # Don't accidentally apply a patch against an outer Git working tree.
    host = dict(os.environ, GIT_CEILING_DIRECTORIES=str(out))
    for name in ("GIT_DIR", "GIT_WORK_TREE", "GIT_INDEX_FILE"):
        host.pop(name, None)
    cross = host.copy()
    if "PKG_CONFIG_PATH" in cross:
        cross.setdefault("PKG_CONFIG_PATH_FOR_BUILD", cross.pop("PKG_CONFIG_PATH"))
    cross.pop("LIBRARY_PATH", None)
    sources = {k: prepare(SOURCES[k], archives[k], out, host)
               for k in want if k != "legacy" or legacy or egl}
    if window:
        # Keep WSI experiments separate from the known-good pbuffer tree.
        opts = SOURCES["legacy"]
        retirement = [] if args.baseline else opts["retirement_patches"]
        window_src = dict(opts, patches=opts["patches"] + opts["window_patches"] + retirement)
        sources["window"] = prepare(window_src, archives["legacy"], out / "window-src", host)
    if scene:
        opts = SOURCES["legacy"]
        app_patches = (opts["patches"] + opts["window_patches"] +
                       opts["retirement_patches"] + opts["scene_patches"])
        sources["scene"] = prepare(dict(opts, patches=app_patches), archives["legacy"],
                                   out / "scene-src", host)
    prefix = out / "android-prefix"
    ini = out / "aarch64.ini"
    with ini.open("x") as fp:
        run([sys.executable, ROOT / "tools/android_cross.py", ndk, prefix], out, host, stdout=fp)

    def compile_tree(name, source, *targets, native=False, extra=(), config=None):
        env = host if native else cross
        flags = (CONFIG / ((config or name) + ".args")).read_text().splitlines()
        platform = [] if native else ["--cross-file", ini, "--libdir", "lib"]
        run(["meson", "setup", name, sources[source], "--wrap-mode=nofallback",
             *platform, *extra, *flags], out, env)
        run(["ninja", "-C", name, "-j", str(args.jobs), *targets], out, env)
        return out / name

    compile_tree("drm-build", "libdrm", "install", extra=("--prefix", prefix))
    artifacts = []
    if legacy:
        shutil.copyfile(ROOT / "demo/rose_zink.c", sources["legacy"] / "src/gallium/rose_zink.c")
        legacy_dir = compile_tree("android-legacy", "legacy", "src/gallium/rose-zink")
        artifacts.append(legacy_dir / "src/gallium/rose-zink")
    if egl:
        egl_dir = compile_tree("android-egl", "legacy")
        package = out / "rose-egl"
        run([sys.executable, ROOT / "tools/egl_bundle.py", ndk, egl_dir, package], out, host)
        artifacts.extend(sorted(package.iterdir()))
    if window:
        window_dir = compile_tree("android-window", "window")
        package = out / "rose-window"
        run([sys.executable, ROOT / "tools/egl_bundle.py", ndk, window_dir, package, "--window"],
            out, host)
        artifacts.extend(sorted(package.iterdir()))
        if pace:
            package = out / "rose-pace"
            run([sys.executable, ROOT / "tools/egl_bundle.py", ndk, window_dir, package, "--pace"],
                out, host)
            artifacts.extend(sorted(package.iterdir()))
            artifacts.append(out / "rose-pace-stock")
        if bridge:
            package = out / "rose-bridge"
            run([sys.executable, ROOT / "tools/egl_bundle.py", ndk, window_dir, package, "--bridge"],
                out, host)
            artifacts.extend(sorted(package.iterdir()))
        if compare:
            run([sys.executable, "-B", ROOT / "tools/build_vk.py", ndk, out / "rose-vk"], out, host)
            package = out / "rose-pattern"
            run([sys.executable, "-B", ROOT / "tools/egl_bundle.py", ndk, window_dir, package, "--pattern"],
                out, host)
            artifacts.extend(sorted(package.iterdir()))
            artifacts.extend([out / "rose-pattern-stock", out / "rose-vk"])
    if scene:
        scene_dir = compile_tree("android-scene", "scene", config="android-window")
        package = out / "rose-preview"
        run([sys.executable, "-B", ROOT / "tools/scene_bundle.py", ndk, scene_dir, package], out, host)
        artifacts.extend(sorted(package.iterdir()))
    if modern:
        modern_dir = compile_tree("android-zink", "mesa")
        artifacts.extend(modern_dir / f for f in (
            "src/gallium/targets/dri/libgallium_dri.so", "src/egl/libEGL.so",
            "src/mesa/glapi/es2api/libGLESv2.so"))
    if pvr:
        native = compile_tree("host-build", "mesa", native=True)
        run([sys.executable, ROOT / "tools/usc.py", sources["mesa"], native, out / "rose-usc"],
            out, host)
        generators = ("imagination/pdsc", "compiler/clc", "compiler/spirv",
                      "imagination/pco/uscgen")
        paths = [str(native / "src" / directory) for directory in generators]
        cross["PATH"] = os.pathsep.join([*paths, cross["PATH"]])
        pvr_dir = compile_tree("android-pvr", "mesa")
        artifacts.append(pvr_dir / "src/imagination/vulkan/libvulkan_powervr_mesa.so")
    lines = []
    for path in artifacts:
        with path.open("rb") as fp:
            hdr = fp.read(20)
        if hdr[:6] != b"\x7fELF\x02\x01" or hdr[18:20] != b"\xb7\x00":
            raise SystemExit(f"Not AArch64 ELF64: {path}")
        lines.append(f"{digest(path)}  {path.relative_to(out)}")
    (out / "SHA256SUMS").write_text("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("zink", "egl", "window", "pace", "bridge", "scene", "compare",
                                           "pvr", "zink-modern", "all"))
    parser.add_argument("--ndk", type=Path, required=True)
    parser.add_argument("--baseline", action="store_true",
                        help="build the pre-retirement window or pace control in a separate tree")
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--cache", type=Path, default=ROOT / "cache")
    parser.add_argument("--fetch", action="store_true", help="download missing source archives")
    parser.add_argument("-j", "--jobs", type=int, default=4)
    if sys.version_info < (3, 12):
        parser.error("Python 3.12+ required")
    build(parser.parse_args())
