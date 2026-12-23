# SPDX-License-Identifier: MIT
"""Run without a phone, GPU or network."""
from copy import deepcopy
import json
from pathlib import Path
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import run_android
import vulkan_check as v


class CompareTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((ROOT / "data/compare-f72.json").read_text(encoding="utf-8"))

    def test_physical_and_host(self):
        self.assertEqual(v.verify(self.data), {
            "processes": 15, "frames": 255, "pixels": 16711680,
            "vulkan_samples": 2789088, "reference_frames": 17,
        })
        self.assertEqual(sum(v.reference(i)[1] for i in range(17)), 738840)
        for i in (-1, 17, True, 1.0):
            with self.assertRaises(ValueError):
                v.reference(i)
        for backend in ("zink", "stock"):
            for trial in self.data["groups"][backend]["attempts"]:
                self.assertEqual(trial["events"][-2], "stage=queue buffers=6 sync_files=17 stride=256")

    def test_independent_pixels(self):
        # Check the optimized row-based reference against a pixel-by-pixel one.
        ink = [bytes.fromhex(c + "ff") for c in ("461a0b", "803219", "e97839", "f2e6df")]
        base = bytes.fromhex("030100ff")
        for n in (0, 1, 5, 7, 13, 15, 16):
            image = bytearray()
            changed = drawn = 0
            for y in range(256):
                row = []
                for x in range(256):
                    if n == 16 or min(x, 255 - x) < n or min(y, 255 - y) < (3*n) % 16:
                        row.append(base)
                    else:
                        drawn += 1
                        row.append(ink[(((x + n*5) >> 5) ^ ((y + n*3) >> 4) ^ n) & 3])
                changed += sum(a != b for a, b in zip(row, reversed(row)))
                image.extend(b"".join(row))
            self.assertEqual((drawn, changed, zlib.crc32(image)), v.reference(n))

    def test_renderer_is_not_interchangeable(self):
        host = v.transcript(self.data["host"])
        gpu = v.transcript(self.data["groups"]["vulkan"]["attempts"][0])
        self.assertFalse(v.complete(host, 0))
        self.assertFalse(v.complete(gpu, 0, cpu=True))
        for backend in ("stock", "zink"):
            result = v.transcript(self.data["groups"][backend]["attempts"][0])
            self.assertFalse(v.complete_window(result, 0, stock=backend == "zink"))
            self.assertFalse(v.complete_window(result, 4, stock=backend == "stock"))
        self.assertFalse(v.complete(gpu, 4))

    def test_corrupted_telemetry(self):
        cases = [
            ("vulkan", 0, "GM9446", "other"),
            ("vulkan", 0, "0x24208504", "0x24208505"),
            ("vulkan", 0, "driver=5776728", "driver=0"),
            ("vulkan", 1, "precise=1", "precise=0"),
            ("vulkan", 2, "samples=65536", "samples=65535"),
            ("zink", 2, "mirrored=65536", "mirrored=65535"),
            ("zink", 3, "frame=1", "frame=2"),
            ("zink", 3, "expected=63500", "expected=0"),
            ("zink", 4, "mismatches=0", "mismatches=1"),
            ("zink", -2, "sync_files=17", "sync_files=18"),
            ("stock", -2, "buffers=6", "buffers=3"),
            ("stock", -2, "stride=256", "stride=255"),
            ("stock", 18, "crc=b294a95b", "crc=e4652bd0"),
            ("stock", -1, "pattern_ok", "pattern_ok\nignore"),
        ]
        for backend, index, before, after in cases:
            with self.subTest(backend=backend, before=before):
                data = deepcopy(self.data)
                rows = data["groups"][backend]["attempts"][0]["events"]
                self.assertIn(before, rows[index])
                rows[index] = rows[index].replace(before, after)
                with self.assertRaises(ValueError):
                    v.verify(data)

    def test_missing_or_unfinished_runs(self):
        for mode in ("frames", "extra", "attempts", "cleanup", "host", "repeated_digest"):
            data = deepcopy(self.data)
            group = data["groups"]["zink"]
            last = group["attempts"][-1]
            if mode == "frames":
                last["events"].pop(4)
            elif mode == "extra":
                last["events"].append(last["events"][-1])
            elif mode == "attempts":
                group["attempts"].pop()
            elif mode == "cleanup":
                last["removed"] = False
            elif mode == "host":
                data["host"]["exit"] = 3
            else:
                group["payload_sha256"] = data["groups"]["vulkan"]["payload_sha256"]
            with self.assertRaises(ValueError):
                v.verify(data)

    def test_stock_exploration_is_separate(self):
        controls = self.data["stock_controls"]
        self.assertEqual(len(controls), 17)
        for r in controls:
            self.assertIs(r["removed"], True)
            if r["exit"]:
                self.assertEqual(r["exit"], 4)
                self.assertGreater(r["wrong"], 0)
                self.assertNotEqual(f'{v.reference(r["first_failure"])[2]:08x}', r["crc"])
        attempts = [r.get("wrong", 0) for r in controls if r["variant"] == "retain_two"]
        self.assertEqual(attempts, [0, 0, 14, 16])
        self.assertEqual([r["exit"] for r in controls if r["variant"] == "retain_five"], [0]*4)
        lag = next(r for r in controls if r["variant"] == "delay_20ms")
        self.assertEqual(lag["same_as_previous"], lag["wrong"])

    def test_standalone_payload_markers(self):
        elf = b"\x7fELF\x02\x01" + bytes(10) + b"\x03\x00\xb7\x00"
        vk = (elf + b"libvulkan.so\0libz.so\0gm9446_vulkan_ok\0vkCmdDraw\0"
              b"vkCmdCopyImageToBuffer\0vkGetQueryPoolResults\0PowerVR Rogue GM9446\0")
        gl = (elf + b"libEGL.so\0libGLESv2.so\0libz.so\0libmediandk.so\0libandroid.so\0"
              b"gm9446_pattern_ok\0")
        with tempfile.TemporaryDirectory() as d:
            for name, buf, wrong in (
                ("rose-vk", vk, [gl, vk + b"cpu_reference_ok", vk + b"libEGL.so\0",
                                 vk.replace(b"vkCmdDraw", b"render")]),
                ("rose-pattern-stock", gl, [vk, gl.replace(b"libEGL.so", b"libEGL_rose.so"),
                                            gl.replace(b"libz.so", b"wrong")]),
            ):
                path = Path(d) / name
                path.write_bytes(buf)
                self.assertEqual(set(run_android.payload(path)[0]), {name})
                for bad in wrong:
                    path.write_bytes(bad)
                    with self.assertRaises(RuntimeError):
                        run_android.payload(path)


if __name__ == "__main__":
    unittest.main()
