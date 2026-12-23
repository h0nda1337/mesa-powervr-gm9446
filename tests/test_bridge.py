# SPDX-License-Identifier: MIT
"""Two independent Android processes. These tests use filtered reports only."""
from pathlib import Path
import json
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import run_android as runner


class BridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.sample = json.loads((ROOT / "data/rose-bridge-f72.json").read_text(encoding="utf-8"))
        cls.text = "\n".join(cls.sample["output"])

    def test_all_processes(self):
        self.assertTrue(runner.complete_bridge(self.text, 0))
        self.assertFalse(runner.complete_bridge(self.text, 4))
        self.assertEqual(self.sample["frames_per_process"] * self.sample["independent_processes"], 48)
        header = self.text.splitlines()
        # Either EGL context may be the first to report its creation.
        a = next(i for i, s in enumerate(header) if s.startswith("stage=consumer "))
        b = next(i for i, s in enumerate(header) if s.startswith("stage=producer "))
        header[a], header[b] = header[b], header[a]
        self.assertTrue(runner.complete_bridge("\n".join(header), 0))

    def test_requires_producer_consumer_and_shared_images(self):
        for before, after in [
            ("renderer=zink (PowerVR Rogue GM9446)", "renderer=PowerVR Rogue GM9446"),
            ("stage=consumer renderer=PowerVR", "stage=consumer renderer=Other"),
            ("usage=gpu_sampled", "usage=cpu_read"),
            ("child_ok=1", "child_ok=0"),
            ("stage=handoff buffers=6", "stage=handoff buffers=16"),
            ("sync_files=16", "sync_files=17"),
            ("stride=1088", "stride=1079"),
            ("shared_id_match=1", "shared_id_match=0"),
            ("frame=15", "frame=14"),
            ("pixels=2592000", "pixels=2591999"),
            ("mismatches=0", "mismatches=1"),
            ("result=gm9446_consumer_ok", "result=consumer_failed"),
            ("result=gm9446_bridge_ok", "result=bridge_failed"),
        ]:
            with self.subTest(before=before):
                self.assertIn(before, self.text)
                self.assertFalse(runner.complete_bridge(self.text.replace(before, after, 1), 0))

    def test_orientation_negative_control(self):
        # Removing the horizontal mirror changes two bands at the first
        # boundary. The 128 x 64 overlay masks part of the first band.
        control = self.sample["negative_control"]
        self.assertEqual(control["mismatches"], 2 * 210 * 2400 - 128 * 64)
        self.assertEqual(control["process_exit"], 4)
        self.assertTrue(control["cleanup_verified"])

    def test_refuse_interchanged_binaries(self):
        head = b"\x7fELF\x02\x01" + b"\0" * 10 + b"\x03\x00\xb7\x00"
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for name in ("libglapi.so", "libEGL_rose.so", "libGLESv2_rose.so", "zink_dri.so"):
                (root / name).write_bytes(head + b"libvulkan.so\0")
            common = head + b"libmediandk.so\0libandroid.so\0"
            mesa = common + b"gm9446_bridge_ok\0libEGL_rose.so\0libGLESv2_rose.so\0"
            system = common + b"gm9446_consumer_ok\0libEGL.so\0libGLESv2.so\0"
            (root / "rose-bridge").write_bytes(mesa)
            (root / "rose-consumer").write_bytes(system)
            files, _, digest = runner.payload(root)
            self.assertEqual(len(files), 6)
            self.assertEqual(len(digest), 64)
            (root / "rose-consumer").write_bytes(mesa)
            with self.assertRaises(RuntimeError):
                runner.payload(root)
            (root / "rose-consumer").write_bytes(system + b"libEGL_rose.so\0")
            with self.assertRaises(RuntimeError):
                runner.payload(root)


if __name__ == "__main__":
    unittest.main()
