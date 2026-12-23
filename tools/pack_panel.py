#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Package a local 45-second GM9446 graphics test. Never installs or launches anything."""
import argparse
import hashlib
import os
import secrets
import subprocess
import tempfile
import zipfile
from pathlib import Path
from xml.etree import ElementTree

from scene_bundle import LIBS, PANEL, ROOT

APP = "io.github.h0nda1337.bloodrose.mesa"
ACTIVITY = "android.app.NativeActivity"
NATIVE = "lib/arm64-v8a/"
FILES = [*LIBS, PANEL]


def check_manifest(path):
    manifest = ElementTree.parse(path).getroot()
    ns = "{http://schemas.android.com/apk/res/android}"
    if manifest.get("package") != APP or any("permission" in x.tag for x in manifest.iter()):
        raise RuntimeError("Unexpected package or permissions")
    app = manifest.find("application")
    if app is None or any(app.get(ns + k) != v for k, v in
                          (("hasCode", "false"), ("allowBackup", "false"), ("extractNativeLibs", "true"))):
        raise RuntimeError("Expected only native, extracted demo libraries")
    if [e.tag for e in app] != ["activity"]:
        raise RuntimeError("Expected one activity")
    activity = app.find("activity")
    meta = activity.find("meta-data")
    if (activity.get(ns + "name") != ACTIVITY or meta is None or
            meta.get(ns + "name") != "android.app.lib_name" or meta.get(ns + "value") != "rose_panel"):
        raise RuntimeError("Unexpected native entry point")


def verify_files(apk, bundle):
    with zipfile.ZipFile(apk) as package:
        names = package.namelist()
        expected = {NATIVE + name for name in FILES}
        if (len(set(names)) != len(names) or package.testzip() or
                {n for n in names if n.startswith("lib/")} != expected or
                any(n.endswith(".dex") or n.startswith("assets/") for n in names)):
            raise RuntimeError("Unexpected APK contents")
        for name in FILES:
            contents = package.read(NATIVE + name)
            if contents != (bundle / name).read_bytes() or contents[:6] != b"\x7fELF\x02\x01" or (
                    contents[16:20] != b"\x03\x00\xb7\x00"):
                raise RuntimeError("Invalid or altered library " + name)
            print(hashlib.sha256(contents).hexdigest(), name)


def pack(bundle, framework, apksigner, output, aapt2="aapt2", zipalign="zipalign"):
    if output.exists() or output.suffix.lower() != ".apk" or not output.parent.is_dir():
        raise RuntimeError("Use a new local .apk name in an existing directory")
    src = ROOT / "scene"
    check_manifest(src / "AndroidManifest.xml")
    with tempfile.TemporaryDirectory(prefix="rose-apk-") as tmp:
        work = Path(tmp)
        flat = work / "res.zip"
        unsigned, aligned, signed = [work / f"{s}.apk" for s in ("unsigned", "aligned", "signed")]
        subprocess.run([aapt2, "compile", "--dir", src / "res", "-o", flat], check=True)
        subprocess.run([aapt2, "link", "-o", unsigned, "--manifest", src / "AndroidManifest.xml",
                        "-I", framework, "--min-sdk-version", "31", "--target-sdk-version", "34", flat],
                       check=True)
        with zipfile.ZipFile(unsigned, "a") as package:
            for name in FILES:
                package.write(bundle / name, NATIVE + name, compress_type=zipfile.ZIP_DEFLATED)
        subprocess.run([zipalign, "4", unsigned, aligned], check=True)

        # Throwaway test identity. The keystore stays inside the temporary directory.
        env = {**os.environ, "ROSE_LOCAL_PASS": secrets.token_hex(18)}
        ks = work / "test.p12"
        subprocess.run(["keytool", "-genkeypair", "-keystore", ks, "-storetype", "PKCS12",
                        "-alias", "demo", "-keyalg", "RSA", "-keysize", "3072", "-validity", "90",
                        "-dname", "CN=BloodRose lab", "-storepass:env", "ROSE_LOCAL_PASS",
                        "-keypass:env", "ROSE_LOCAL_PASS"], env=env, check=True)
        signer = ["java", "-jar", apksigner]
        subprocess.run([*signer, "sign", "--ks", ks, "--ks-key-alias", "demo", "--ks-pass",
                        "env:ROSE_LOCAL_PASS", "--out", signed, aligned], env=env, check=True)
        del env
        subprocess.run([*signer, "verify", "--verbose", signed], check=True)
        subprocess.run([zipalign, "-c", "4", signed], check=True)
        info = subprocess.check_output([aapt2, "dump", "badging", signed], text=True)
        required = [f"package: name='{APP}'", f"launchable-activity: name='{ACTIVITY}'",
                    "sdkVersion:'31'", "targetSdkVersion:'34'", "native-code: 'arm64-v8a'"]
        if any(s not in info for s in required):
            raise RuntimeError("Bad package, activity, SDK or ABI")
        perms = subprocess.check_output([aapt2, "dump", "permissions", signed], text=True)
        if "permission" in perms.lower():
            raise RuntimeError("Unexpected permissions")
        verify_files(signed, bundle)
        data = signed.read_bytes()
        with output.open("xb") as fp:
            fp.write(data)
        print(hashlib.sha256(data).hexdigest(), output.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path, help="output from scene_bundle.py")
    parser.add_argument("framework", type=Path, help="platform android.jar or framework-res.apk")
    parser.add_argument("apksigner", type=Path, help="apksigner.jar")
    parser.add_argument("output", type=Path)
    parser.add_argument("--aapt2", default="aapt2")
    parser.add_argument("--zipalign", default="zipalign")
    args = parser.parse_args()
    pack(args.bundle, args.framework, args.apksigner, args.output, args.aapt2, args.zipalign)
