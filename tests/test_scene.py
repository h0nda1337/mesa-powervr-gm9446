# SPDX-License-Identifier: MIT
"""Offline replay of the scene, transfer guards and independent packaging checks."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import pack_panel
import preview
import run_android as runner


class SceneTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((ROOT / "data/scene-f72.json").read_text(encoding="utf-8"))
        cls.last = cls.data["groups"][-1]
        cls.text = preview.expand(cls.last["runs"][0])
        cls.image = (ROOT / "docs/rose-f72.png").read_bytes()

    def test_series_and_cadence(self):
        rows = preview.summarize(self.data)
        self.assertEqual(len(rows), 7)
        self.assertEqual(rows[0], ("full", 18077769, 21480923, 91658384, 76, 236))
        self.assertEqual(rows[-1], ("clock", 12687000, 16292153, 61005923, 231, 236))
        for run in self.last["runs"]:
            result = preview.parse(preview.expand(run), run["exit"])
            self.assertEqual(result["depth"], 24)
            self.assertEqual(result["cadence"]["moving"], 90)
            self.assertEqual(result["cadence"]["late"], 0)
            self.assertEqual(result["cadence"]["skipped"], 0)
            self.assertEqual(result["controls"]["never"]["warm"], 0)
            self.assertEqual(result["poses"][0]["warm"], 141301)
            self.assertEqual(result["poses"][0], result["poses"][-1])
        self.assertEqual(self.last["png_sha256"], self.data["groups"][2]["png_sha256"])

    def test_reject_missing_motion_depth_and_invalid_delivery(self):
        with self.assertRaises(RuntimeError):
            preview.parse(self.text, 4)
        for old, new in [
            ("depth=24", "depth=0"), ("49200", "49199"), ("mesa=22.1.7", "mesa=other"),
            ("GM9446", "software"), ("1080x2400", "1080x1080"),
            ("frame=15 center=2230daef", "frame=15 center=fc4e5a3f"),
            ("frame=60 center=fc4e5a3f", "frame=60 center=12345678"),
            ("title=11764", "title=0"), ("alpha_errors=0", "alpha_errors=1"),
            ("stage=ready frame=10 ns=", "stage=ready frame=11 ns="),
            ("sync_files=61", "sync_files=62"), ("stride=1088", "stride=1000"),
            ("buffers=6", "buffers=1"), ("warm=0", "warm=1"),
            ("mode=recreated center=fc4e5a3f", "mode=recreated center=11111111"),
            ("mode=always center=cbe4fb2d", "mode=always center=fc4e5a3f"),
            ("mode=moving", "mode=recreated"), ("late=0", "late=1"),
            ("moving=90", "moving=89"), ("p95_ns=18131541", "p95_ns=1234"),
            ("result=gm9446_preview_ok", "result=preview_failed"),
        ]:
            with self.subTest(old=old):
                self.assertIn(old, self.text)
                with self.assertRaises(RuntimeError):
                    preview.parse(self.text.replace(old, new, 1), 0)

    def test_real_png_and_corruption(self):
        pose = preview.parse(self.text, 0)["poses"][0]
        self.assertEqual(hashlib.sha256(self.image).hexdigest(), self.last["png_sha256"])
        preview.check_png(self.image, pose)
        for broken in (b"", self.image[:20], self.image[:-1], self.image + b"\n",
                       self.image[:77] + bytes([self.image[77] ^ 1]) + self.image[78:]):
            with self.assertRaises(RuntimeError):
                preview.check_png(broken, pose)
        with self.assertRaisesRegex(RuntimeError, "first pose"):
            preview.check_png(self.image, {**pose, "center": "00000000"})

    def test_capture_guards(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            old = root / "exists.png"
            old.write_bytes(b"unchanged")
            for name, target in (("rose-window", root / "new.png"), ("rose-preview", old),
                                 ("rose-preview", root / "new.jpg"), ("rose-preview", root / "no/a.png")):
                with patch.object(runner, "payload", return_value=({name: root}, {}, "ok")), \
                        patch.object(runner, "single_stock_device") as connect:
                    with self.assertRaisesRegex(RuntimeError, "capture"):
                        runner.run(root, "ok", capture=target)
                    connect.assert_not_called()
            self.assertEqual(old.read_bytes(), b"unchanged")

    def test_cleanup_after_failed_preview(self):
        calls = []
        folder = "/data/local/tmp/rose-zink.ABCDEFGH"

        def shell(*args, **kwargs):
            calls.append(args)
            if "mktemp" in args:
                return 0, folder, ""
            if "sha256sum" in args:
                return 0, "digest", ""
            if "timeout" in args:
                return 4, "result=preview_failed", ""
            return 0, "", ""

        source = {"rose-preview": Path("example")}
        with tempfile.TemporaryDirectory() as d, patch.object(runner, "adb"), \
                patch.object(runner, "single_stock_device", return_value=("A", shell)), \
                patch.object(runner, "payload", return_value=(source, {"rose-preview": "digest"}, "ok")), \
                contextlib.redirect_stdout(io.StringIO()):
            target = Path(d) / "new.png"
            with self.assertRaisesRegex(RuntimeError, "Preview process failed"):
                runner.run(Path(d), "ok", capture=target)
            self.assertFalse(target.exists())
            self.assertEqual(calls[-3:], [("rm", "-f", folder + "/rose-preview", folder + "/frame.png"),
                                          ("rmdir", folder), ("test", "!", "-e", folder)])

    def test_manifest_and_packaging(self):
        manifest = ROOT / "scene/AndroidManifest.xml"
        pack_panel.check_manifest(manifest)
        with tempfile.TemporaryDirectory() as d, contextlib.redirect_stdout(io.StringIO()):
            root = Path(d)
            changed = root / "bad.xml"
            changed.write_text(manifest.read_text().replace("<uses-sdk", "<uses-permission/><uses-sdk"))
            with self.assertRaises(RuntimeError):
                pack_panel.check_manifest(changed)
            apk = root / "test.apk"
            header = b"\x7fELF\x02\x01" + b"\0" * 10 + b"\x03\x00\xb7\x00"
            with zipfile.ZipFile(apk, "w") as package:
                for name in pack_panel.FILES:
                    lib = root / name
                    lib.write_bytes(header + name.encode())
                    package.write(lib, pack_panel.NATIVE + name)
            pack_panel.verify_files(apk, root)
            (root / pack_panel.PANEL).write_bytes(header)
            with self.assertRaisesRegex(RuntimeError, "altered"):
                pack_panel.verify_files(apk, root)
            with zipfile.ZipFile(apk, "a") as package:
                package.writestr("classes.dex", b"")
            with self.assertRaisesRegex(RuntimeError, "contents"):
                pack_panel.verify_files(apk, root)

    @unittest.skipUnless(shutil.which("cc"), "C compiler unavailable")
    def test_clock(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "check"
            subprocess.run(["cc", "-x", "c", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", ROOT / "scene", "-", "-o", exe], check=True, input=r"""
#include <assert.h>
#include "rose_clock.h"
int main(void) {
    struct rose_clock c = {0};
    assert(!rose_advance(&c, 0, 0));
    assert(rose_advance(&c, 1, 120000000));
    assert(!rose_time(&c, 120000000));
    assert(rose_advance(&c, 120000000, 180000000));
    assert(c.missed == 0 && c.origin == 180000000 && c.next == c.origin + ROSE_STEP_NS);
    uint64_t due = c.next;
    assert(rose_time(&c, due) > .033f && rose_time(&c, due) < .034f);
    assert(!rose_advance(&c, due-1, due));
    assert(rose_advance(&c, due+10000, due+2*ROSE_STEP_NS+1));
    assert(c.missed == 2 && c.next == due+3*ROSE_STEP_NS);
    c.next = 0;
    assert(rose_advance(&c, 900000000, 900001000));
    assert(c.missed == 2 && c.next == 900000000+ROSE_STEP_NS);
}
""", text=True)
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
