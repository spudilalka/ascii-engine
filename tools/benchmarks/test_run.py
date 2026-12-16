import tempfile
from pathlib import Path
import unittest

from run import analyze, proportions


class TraceAnalysisTests(unittest.TestCase):
    def test_interpolated_percentiles(self):
        self.assertIsNone(proportions([]))
        self.assertEqual(proportions([10, 20, 30])["p50"], 20)
        self.assertEqual(proportions([10, 20, 30])["p95"], 29)

    def test_separate_outputs_callbacks_and_steady_allocations(self):
        with tempfile.TemporaryDirectory() as folder:
            trace = Path(folder) / "probe.trace"
            trace.write_text(
                "texture_alloc 45\n"
                "frame 10000000 1 8000000 420000 120000\n"
                "frame 11000000 2 9000000 650000 250000\n"
                "callback 21000000 2\n"
                "gpu 9000000 1 310000\n"
                "texture_upload 22000000\n"
                "frame 30000000 2 28000000 500000 150000\n"
                "frame 45000000 1 41000000 700000 800000\n"
                "callback 49000000 1\n"
                "gpu 41000000 1 330000\n"
                "cursor 55000000\n"
                "frame 75000000 1 70000000 430000 250000\n"
                "callback 90000000 1\n"
                "texture_alloc 150000000\n",
                encoding="utf-8",
            )
            report = analyze(trace, 1000, 100001000, ["DP-1", "HDMI-A-1"], 60)

        first = report["surfaces"]["DP-1"]
        second = report["surfaces"]["HDMI-A-1"]
        self.assertEqual(first["submissions_hz"], 30)
        self.assertEqual(second["submissions"], 2)
        self.assertAlmostEqual(first["gpu_ms"]["mean"], .32)
        self.assertEqual(first["interval_ms"]["max"], 35)
        self.assertEqual(first["longest_intervals"][0]["swap_ms"], .8)
        self.assertIsNone(first["longest_intervals"][0]["previous_callback_ms"])
        self.assertEqual(first["longest_intervals"][1]["previous_callback_ms"], 4)
        self.assertEqual(second["interval_ms"]["max"], 19)
        self.assertEqual(report["before_window"]["texture_alloc"], 1)
        self.assertEqual(report["steady_counters"]["texture_alloc"], 0)
        self.assertEqual(report["steady_counters"]["texture_upload"], 1)
        self.assertEqual(report["cursor_hz"], 10)


if __name__ == "__main__":
    unittest.main()
