# SPDX-License-Identifier: MIT
"""Timing parser, paired workload and device cleanup tests. No ADB or NDK."""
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
import pace
import run_android as runner


def fixture(stock=False, reverse=False):
    driver = "stock" if stock else "zink"
    order = ("upload", "resident") if reverse else ("resident", "upload")
    rows = [
        "stage=reader format=RGBA8 size=1080x2400",
        f"stage=pace driver={driver} renderer={pace.RENDERERS[driver]}",
        f"stage=timing first={order[0]} warm=8 samples=60 init_ns=1000000",
    ]
    for scene in order:
        for frame in range(68):
            verify = 2592000 if frame in (0, 1, 67) else 0
            update = 70000000 if frame < 8 else 1000000 if scene == "resident" else 15000000
            after = 100000000 if verify else 500000
            rows.append(f"sample={scene},{frame},{update},2000000,3000000,4000000,{after},{verify}")
    rows.extend([f"stage=queue buffers={1 if stock else 6} sync_files=136 stride=1088",
                 "result=gm9446_pace_ok"])
    return "\n".join(rows)


class TimingTests(unittest.TestCase):
    def test_physical_series(self):
        for series, expected in [
            ("baseline", {"zink": (19.59, 27.17, 239), "stock": (12.34, 16.153, 3)}),
            ("fixed", {"zink": (11.17, 12.678, 0)}),
        ]:
            files = sorted((ROOT / "data/pace" / series).glob("*.json"))
            traces = [json.loads(path.read_text(encoding="utf-8")) for path in files]
            summary = pace.summarize(traces)
            self.assertEqual(set(summary), set(expected))
            for name, ref in expected.items():
                item = summary[name]
                self.assertEqual(item["processes"], 4)
                self.assertEqual(item["resident"]["ready"]["over_60hz"], 0)
                self.assertEqual(item["upload"]["first_draw"]["n"], 2)
                ready = item["upload"]["ready"]
                self.assertEqual(ready["n"], 240)
                self.assertEqual((ready["p50_ms"], ready["p95_ms"], ready["over_60hz"]), ref)
            for t in traces:
                self.assertRegex(t["sha256"], r"^[0-9a-f]{64}$")
                self.assertEqual(t["sync_files"], 136)
                self.assertEqual(t["stride"], 1088)
                self.assertEqual(t["buffers"], 6 if t["driver"] == "zink" else 1)

    def test_final_window_control(self):
        r = json.loads((ROOT / "data/rose-window-recheck-f72.json").read_text(encoding="utf-8"))
        self.assertTrue(runner.complete_readback(True, "\n".join(r["output"]), 0, window=True))
        self.assertEqual(r["output"][-2:], ["process_exit=0", "temporary_directory_removed=yes"])
        self.assertEqual(r["independent_processes"] * r["frames_per_process"], 24)

    def test_control_can_reuse_a_single_buffer(self):
        output = fixture(stock=True, reverse=True)
        self.assertEqual(pace.parse(output, "stock", True)["buffers"], 1)
        with self.assertRaises(ValueError):
            pace.parse(fixture().replace("buffers=6", "buffers=1"), "zink", False)

    def test_wrong_renderer_order_or_counters(self):
        for source, target in [
            ("GM9446", "other"),
            ("result=", "sample=resident,0,1,2,3,4,5,2592000\nresult="),
            ("resident,67,", "resident,66,"),
            ("upload,2,", "resident,2,"),
            ("stride=1088", "stride=1079"),
            ("sync_files=136", "sync_files=137"),
            ("2592000", "0"),
            ("gm9446_pace_ok", "pace_failed"),
            ("1000000,", "-1,"),
            ("samples=60", "samples=61"),
        ]:
            text = fixture().replace(source, target, 1)
            with self.subTest(text=source), self.assertRaises(ValueError):
                pace.parse(text, "zink", False)
        with self.assertRaises(ValueError):
            pace.parse(fixture(), "zink", True)
        with self.assertRaises(ValueError):
            pace.parse(fixture(), "stock", False)

    def test_statistics_skip_warmup_and_post_ready(self):
        traces = [pace.parse(fixture(reverse=rev), "zink", rev) for rev in (True, False)]
        result = pace.summarize(traces)["zink"]
        self.assertEqual(result["resident"]["ready"],
                         dict(n=120, p50_ms=10, p95_ms=10, max_ms=10, over_60hz=0))
        self.assertEqual(result["upload"]["ready"]["p50_ms"], 24)
        self.assertEqual(result["upload"]["ready"]["over_60hz"], 120)
        self.assertEqual(result["resident"]["after_ready"]["max_ms"], 100)
        self.assertEqual(result["resident"]["first_draw"]["p50_ms"], 79)
        self.assertEqual(result["upload"]["first_draw"]["n"], 1)
        self.assertEqual(pace.stats([x * 1000000 for x in range(1, 21)])["p95_ms"], 19)
        self.assertEqual(pace.stats([16666666, 16666667])["over_60hz"], 1)

    def test_wrong_timing_cli_stops_before_upload(self):
        with patch.object(runner, "payload", return_value=({"rose-zink": None}, {}, "ok")), \
                patch.object(runner, "single_stock_device") as detect:
            with self.assertRaisesRegex(RuntimeError, "Timing options"):
                runner.run(Path("rose-zink"), "ok", upload_first=True)
            detect.assert_not_called()

    def test_distinct_drivers_can_be_grouped_but_not_different_builds(self):
        one = pace.parse(fixture(), "zink", False)
        other = pace.parse(fixture(stock=True), "stock", False)
        self.assertEqual(set(pace.summarize([one, other])), {"zink", "stock"})
        with self.assertRaisesRegex(ValueError, "Multiple zink"):
            pace.summarize([dict(one, sha256="a" * 64), dict(one, sha256="b" * 64)])

    def test_runner_trace_only_after_verified_cleanup(self):
        folder = "/data/local/tmp/rose-zink.testterm"
        test = folder + "/rose-pace-stock"

        for outcome in ("ok", "exit", "incomplete", "cleanup"):
            actions = []

            def shell(*args, **kwargs):
                actions.append(args)
                if args[0:2] == ("toybox", "mktemp"):
                    return 0, folder, ""
                if args[0:2] == ("toybox", "sha256sum"):
                    return 0, "ok  " + test, ""
                if args[0:2] == ("toybox", "timeout"):
                    self.assertEqual(args[-2:], (test, "--upload-first"))
                    self.assertFalse(any("LD_LIBRARY_PATH" in s for s in args))
                    output = fixture(stock=True, reverse=True)
                    if outcome == "incomplete":
                        output = output[:-10]
                    return 4 if outcome == "exit" else 0, output, ""
                if args[0] == "test" and outcome == "cleanup":
                    return 1, "", ""
                return 0, "", ""

            source = {"rose-pace-stock": Path("rose-pace-stock")}
            with self.subTest(outcome=outcome), tempfile.TemporaryDirectory() as d, \
                    patch.object(runner, "payload", return_value=(source, {"rose-pace-stock": "ok"}, "ok")), \
                    patch.object(runner, "single_stock_device", return_value=("A", shell)), \
                    patch.object(runner, "adb"), contextlib.redirect_stdout(io.StringIO()):
                trace = Path(d) / "trace.json"
                if outcome == "ok":
                    runner.run(source["rose-pace-stock"], "ok", True, trace)
                    data = json.loads(trace.read_text())
                    self.assertEqual(data["driver"], "stock")
                    self.assertEqual(data["first"], "upload")
                    with self.assertRaisesRegex(RuntimeError, "new local trace"):
                        runner.run(source["rose-pace-stock"], "ok", True, trace)
                else:
                    with self.assertRaises(RuntimeError):
                        runner.run(source["rose-pace-stock"], "ok", True, trace)
                    self.assertFalse(trace.exists())
                self.assertEqual(actions[-3:], [("rm", "-f", test), ("rmdir", folder),
                                                ("test", "!", "-e", folder)])


if __name__ == "__main__":
    unittest.main()
