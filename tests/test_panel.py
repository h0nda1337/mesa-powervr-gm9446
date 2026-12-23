# SPDX-License-Identifier: MIT
"""Check the physical-panel traces without a connected phone."""
import json
from pathlib import Path
import statistics
import unittest


class PanelTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = json.loads((Path(__file__).resolve().parents[1] /
                               "data/panel-f72.json").read_text(encoding="utf-8"))

    def test_screen_lifecycle(self):
        d = self.data
        self.assertEqual(d["build"], "CPH2205_11_F.72")
        self.assertEqual(d["physical_size"], [1080, 2400])
        self.assertEqual(d["surface_size"], [1080, 2290])
        self.assertEqual(d["system_timeout_ms_before"], 30000)
        self.assertEqual(d["system_timeout_ms_after"], d["system_timeout_ms_before"])
        first, second = d["first"], d["second"]
        self.assertEqual(first["sleep_reason"], "timeout")
        self.assertEqual(sum(row["message"].startswith("stage=surface")
                             for row in first["events"]), 2)
        self.assertEqual(second["observed"], "awake_until_timer")
        self.assertEqual(second["layer_changes"], 0)
        self.assertEqual([row["message"] for row in second["events"]], [
            "stage=surface renderer=zink_GM9446 size=1080x2290 depth=24 triangles=49200",
            "stage=window keep_screen_on=1", "stage=first_swap ok=1",
            "stage=window keep_screen_on=0", "stage=finish reason=timer swaps=1347 missed=0"])
        self.assertEqual([row["after_ms"] for row in second["events"]], [0, 0, 96, 45005, 45005])

    def test_intervals(self):
        for sample in self.data["first"]["separate_samples"]:
            dt = sample["intervals_ns"]
            self.assertEqual(sum(dt), sample["span_ns"])
            self.assertEqual(len(dt)+1, sample["unique_timestamps"])
            self.assertEqual(round(len(dt)*1e9/sum(dt), 3), sample["fps"])
        d = self.data["second"]
        dt = d["intervals_ns"]
        self.assertEqual(len(dt), 1320)
        self.assertEqual(len(dt)+1, d["unique_presentation_times"])
        self.assertTrue(all(type(t) is int and t > 0 for t in dt))
        self.assertEqual(sum(dt), 43996518156)
        self.assertEqual(round(len(dt)*1e9/sum(dt), 4), 30.0024)
        self.assertEqual(statistics.median(dt), 33081269.5)
        self.assertEqual(sorted(dt)[(95*len(dt)+99)//100-1], 33240847)
        self.assertEqual(sum(t > 42000000 for t in dt), 29)
        self.assertEqual(max(dt), 49785461)


if __name__ == "__main__":
    unittest.main()
