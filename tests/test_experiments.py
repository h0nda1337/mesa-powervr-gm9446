# SPDX-License-Identifier: MIT
"""Offline tests. Never invoke ADB or require an Android SDK."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import run_android as runner
import vk_caps as caps


def record(name):
    return json.loads((ROOT / "data" / (name + ".json")).read_text(encoding="utf-8"))


class ProfileTests(unittest.TestCase):
    def test_sample_and_version_selection(self):
        data = record("cph2205-f72")
        self.assertEqual(caps.project(data), data)
        with contextlib.redirect_stdout(io.StringIO()) as output:
            caps.report(data)
        self.assertIn("22.1.7 | extension names pass", output.getvalue())
        self.assertIn("26.3.3 | missing VK_KHR_maintenance5, VK_KHR_dynamic_rendering",
                      output.getvalue())

    def test_filter_reduces_android_report(self):
        sample = record("cph2205-f72")
        props = dict(sample["properties"], limits=sample["limits"], pipelineCacheUUID=[42])
        device = {"properties": props, "features": sample["features"],
                  "extensions": [{"extensionName": n} for n in sample["device_extensions"]]}
        raw = {"devices": [device], "extensions": sample["instance_extensions"], "extra": 1}
        self.assertEqual(caps.project(raw), sample)
        with self.assertRaises(ValueError):
            caps.project(dict(raw, devices=[device, device]))
        props["deviceID"] = 0
        with self.assertRaises(ValueError):
            caps.project(raw)

    def test_invalid_extension(self):
        with self.assertRaises(ValueError):
            caps.extensions(["VK_TEST_invalid name"])


class RunnerTests(unittest.TestCase):
    def setUp(self):
        # Tests that need ADB supply an explicit fake. All other calls are errors.
        blocked = patch.object(runner, "adb", side_effect=AssertionError("unexpected ADB call"))
        self.addCleanup(blocked.stop)
        blocked.start()

    def test_published_runs_and_negative_controls(self):
        cases = [(False, "rose-zink-f72"), (True, "rose-egl-f72"),
                 (True, "rose-egl-rebuild-f72")]
        for egl, name in cases:
            with self.subTest(name=name):
                report = record(name)
                output = "\n".join(report["output"])
                self.assertTrue(runner.complete_readback(egl, output, 0))
                self.assertFalse(runner.complete_readback(egl, output, 139))
                self.assertFalse(runner.complete_readback(not egl, output, 0))
                for old, new in (("mismatches=0", "mismatches=1"), ("frame=1", "frame=0"),
                                 ("renderer=zink", "renderer=software"), ("result=", "ignored=")):
                    self.assertFalse(runner.complete_readback(egl, output.replace(old, new), 0))
                for row in report["output"]:
                    if " pixels=" in row:
                        self.assertFalse(runner.complete_readback(egl, output.replace(row, ""), 0))
                        self.assertFalse(runner.complete_readback(egl, output + "\n" + row, 0))

    def test_reject_wrong_device_before_upload(self):
        header = "List of devices attached\n"
        for devices, usb, model in (("", "", ""), ("A device\nB device", "", ""),
                                    ("A unauthorized", "", ""), ("A device", "B", ""),
                                    ("A device", "A", "other")):
            answers = [(0, header + devices, ""), (0, usb, ""), (0, model, "")]
            with patch.object(runner, "adb", side_effect=answers) as fake:
                with self.assertRaises(RuntimeError):
                    runner.single_stock_device()
                self.assertFalse(any("push" in call.args for call in fake.call_args_list))

    def test_payload_and_hash_checked_locally(self):
        with tempfile.TemporaryDirectory() as d:
            file = Path(d) / "sample"
            file.write_bytes(b"not an ELF")
            with self.assertRaisesRegex(RuntimeError, "arm64 ELF"):
                runner.payload(file)
            with patch.object(runner, "payload", return_value=({}, {}, "correct")):
                with self.assertRaisesRegex(RuntimeError, "SHA-256 mismatch"):
                    runner.run(file, "wrong")

    def test_cleanup_on_failed_upload(self):
        folder = "/data/local/tmp/rose-zink.ABCDEFGH"
        actions = []

        def shell(*args, **kwargs):
            actions.append(args)
            return 0, folder, ""

        sources = {"rose-zink": Path("demo")}
        with patch.object(runner, "payload", return_value=(sources, {}, "test")), \
                patch.object(runner, "single_stock_device", return_value=("A", shell)), \
                patch.object(runner, "adb", side_effect=RuntimeError("transfer interrupted")), \
                contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(RuntimeError, "transfer interrupted"):
                runner.run(Path("example-file"), "test")
        self.assertEqual(actions[1:], [("rm", "-f", folder + "/rose-zink"),
                                      ("rmdir", folder), ("test", "!", "-e", folder)])


if __name__ == "__main__":
    unittest.main()
