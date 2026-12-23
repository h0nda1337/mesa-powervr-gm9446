# SPDX-License-Identifier: MIT
"""Replay long motion, isolate reader overhead and exercise ADB lifecycle with mocks."""
import contextlib
from copy import deepcopy
import hashlib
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
import preview
import sustain as s


class SustainTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = ROOT / "data/sustain"
        cls.traces = {f.stem: json.loads(f.read_text(encoding="utf-8"))
                      for f in sorted(directory.glob("*.json"))}
        cls.short = cls.traces["01-endpoints"]
        cls.full = cls.traces["pilot"]

    def test_replay_long_runs(self):
        for name, trace in self.traces.items():
            with self.subTest(name=name):
                result = s.replay(trace)
                m = result["summary"]
                self.assertEqual(m["frames"], 1350)
                self.assertEqual(len(result["ns"]), 1352)
                self.assertEqual(m["late"], sum(t[-1] >= 33333333 for t in result["ns"][2:]))
                self.assertEqual(m["skipped"], sum(t[-1] // 33333333 for t in result["ns"][2:]))
                self.assertEqual(result["sync_files"], 1352)
                self.assertEqual(result["stride"], 1088)
                self.assertEqual(result["buffers"], 6)
                samples = 3 if name.endswith("-endpoints") else 17
                self.assertEqual(len(result["checkpoints"]), samples)
                self.assertEqual(result["checkpoints"][-1][0], 1351)

    def test_sampling_effect_on_pilot(self):
        pilot = self.full["ns"][2:]
        self.assertEqual(set(sorted(range(len(pilot)), key=lambda i: -pilot[i][-1])[:14]),
                         set(range(90, 1350, 90)))
        reference = json.loads((ROOT / "data/scene-f72.json").read_text(encoding="utf-8"))
        pose = reference["groups"][-1]["runs"][0]["events"][2]
        for point in self.short["checkpoints"][:2]:
            self.assertIn(f"center={point[1]} border={point[2]}", pose)

    def test_same_binary_and_fixed_order(self):
        ordered = [t for name, t in self.traces.items() if name != "pilot"]
        self.assertEqual([t["sampling"] for t in ordered],
                         ["endpoints", "periodic", "periodic", "endpoints"])
        self.assertEqual(len({t["sha256"] for t in ordered}), 1)
        self.assertNotEqual(ordered[0]["sha256"], self.full["sha256"])
        self.assertEqual([s.after_checkpoints(t)["hits"] for t in ordered], [0, 14, 13, 0])
        for label, late, high, worst in (("periodic", 1, 26851691, 33475293),
                                         ("endpoints", 0, 18074500, 21382333)):
            rows = [row for t in ordered if t["sampling"] == label for row in t["ns"][2:]]
            self.assertEqual(len(rows), 2700)
            m = s.summary(rows)
            self.assertEqual((m["late"], m["skipped"], m["p99_ns"], m["max_ns"]),
                             (late, late, high, worst))

    def test_repeat_with_the_new_executable(self):
        data = json.loads((ROOT / "data/scene-recheck-f72.json").read_text(encoding="utf-8"))
        self.assertEqual(data["sha256"], self.short["sha256"])
        self.assertEqual(data["build"], self.short["build"])
        self.assertIs(data["removed"], True)
        report = preview.parse("\n".join(data["events"]), data["exit"])
        self.assertEqual(report["cadence"]["late"], 0)
        self.assertEqual(report["poses"][0]["center"], self.short["checkpoints"][0][1])
        self.assertEqual(report["poses"][0]["border"], self.short["checkpoints"][0][2])
        image = (ROOT / "docs/rose-f72.png").read_bytes()
        self.assertEqual(hashlib.sha256(image).hexdigest(), data["png_sha256"])
        preview.check_png(image, report["poses"][0])

    def test_counters_and_rounding(self):
        step = 33333333
        values = [step-1, step, step+1, 2*step, 5*step+9]
        q = s.summary([[0, 7, 9, n] for n in values])
        self.assertEqual(q["late"], 4)
        self.assertEqual(q["skipped"], 9)
        self.assertEqual(q["p50_ns"], values[2])
        self.assertEqual(q["phase_p95_ns"], [0, 7, 2, 5*step])
        self.assertEqual(s.percentile(list(range(1, 101)), 95), 95)
        with self.assertRaises(RuntimeError):
            s.summary([])

    def test_corrupt_records(self):
        for case in ("missing", "substitute", "negative", "wrong_clock", "repeated_pose",
                     "bad_label", "skips", "p95", "cleanup", "static", "sync", "memory", "shape"):
            with self.subTest(case=case):
                t = deepcopy(self.full)
                if case == "missing":
                    t["ns"].pop(42)
                elif case == "substitute":
                    t["scene"] = t["scene"].replace("GM9446", "software")
                elif case == "negative":
                    t["ns"][2][0] = -1
                elif case == "wrong_clock":
                    t["ns"][29][1] = t["ns"][29][2]+1
                elif case == "repeated_pose":
                    t["checkpoints"][-1][1] = t["checkpoints"][3][1]
                elif case == "bad_label":
                    t["sampling"] = "endpoints"
                elif case == "skips":
                    t["summary"]["skipped"] += 1
                elif case == "p95":
                    t["summary"]["p95_ns"] += 1
                elif case == "cleanup":
                    t["removed"] = False
                elif case == "static":
                    t["checkpoints"][0][2] = "12341234"
                elif case == "sync":
                    t["sync_files"] = 1353
                elif case == "memory":
                    t["checkpoints"][-1][3] = t["checkpoints"][0][3]-1
                else:
                    t["ns"][20].append(123)
                with self.assertRaises(RuntimeError):
                    s.replay(t)

    def test_preflight_blocks_bad_options(self):
        with tempfile.TemporaryDirectory() as d, patch.object(runner, "single_stock_device") as phone:
            root = Path(d)
            target = root / "long.json"
            exe = root / "rose-preview"
            exe.write_bytes(b"old")
            with patch.object(runner, "payload", return_value=({"rose-preview": exe}, {}, "ok")):
                for opts in (dict(sustain_file=target), dict(endpoints=True),
                             dict(capture=root / "new.png", sustain_file=target),
                             dict(sustain_file=exe), dict(upload_first=True, sustain_file=target)):
                    with self.assertRaises(RuntimeError):
                        runner.run(root, "ok", **opts)
                exe.write_bytes(b"gm9446_sustain_ok")
                with self.assertRaises(RuntimeError):
                    runner.run(root, "ok", sustain_file=target, endpoints=True)
                target.write_text("existing", encoding="utf-8")
                with self.assertRaises(RuntimeError):
                    runner.run(root, "ok", sustain_file=target)
                self.assertEqual(target.read_text(encoding="utf-8"), "existing")
            phone.assert_not_called()

    def test_defer_trace_until_cleanup(self):
        folder = "/data/local/tmp/rose-zink.ABCDEFGH"
        trace = self.short
        calls = []
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            out = root / "new.json"
            exe = root / "rose-preview"
            exe.write_bytes(b"gm9446_sustain_ok\0--endpoints\0")

            def shell(*args, **opts):
                calls.append(args)
                self.assertFalse(out.exists())
                if "mktemp" in args:
                    return 0, folder, ""
                if "sha256sum" in args:
                    return 0, "filehash", ""
                if "timeout" in args:
                    self.assertIn("--endpoints", args)
                    self.assertIn("75", args)
                    self.assertEqual(opts["seconds"], 90)
                    return 0, "test", ""
                if "rmdir" in args and fail_cleanup:
                    raise RuntimeError("simulate disconnect")
                return 0, "", ""

            source = ({"rose-preview": exe}, {"rose-preview": "filehash"}, trace["sha256"])
            parsed = s.replay(trace)
            original = s.parse

            def parse(data, *args, **kwargs):
                return deepcopy(parsed) if data == "test" else original(data, *args, **kwargs)

            with patch.object(runner, "payload", return_value=source), patch.object(runner, "adb"), \
                    patch.object(runner, "single_stock_device", return_value=("A", shell)), \
                    patch.object(s, "parse", side_effect=parse), contextlib.redirect_stdout(io.StringIO()):
                fail_cleanup = True
                with self.assertRaisesRegex(RuntimeError, "confirm cleanup"):
                    runner.run(root, trace["sha256"], sustain_file=out, endpoints=True)
                self.assertFalse(out.exists())
                fail_cleanup = False
                runner.run(root, trace["sha256"], sustain_file=out, endpoints=True)
                self.assertEqual(json.loads(out.read_text(encoding="utf-8")), trace)
                self.assertEqual(calls[-3:], [("rm", "-f", folder + "/rose-preview"),
                                              ("rmdir", folder), ("test", "!", "-e", folder)])


if __name__ == "__main__":
    unittest.main()
