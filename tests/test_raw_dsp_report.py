"""Host controls for quantile reporting without GDB or target hardware."""

import importlib.util
import unittest
from pathlib import Path

source = Path(__file__).resolve().parents[1] / "scripts/raw_dsp_report.py"
spec = importlib.util.spec_from_file_location("raw_dsp_report", source)
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)


class RawDspReportTest(unittest.TestCase):
    def test_p99_ignores_one_percent_outliers_and_preserves_maximum(self):
        histogram = [0] * report.BINS
        histogram[0] = 990
        histogram[-1] = 10
        summary = report.summarize(
            dict(
                calls=1000,
                total=990 * 512 + 10 * 600000,
                overruns=10,
                last=512,
                max=600000,
            ),
            histogram,
            480000,
            480000000,
        )
        self.assertEqual(summary["p99_upper_cycles"], 512)
        self.assertEqual(summary["maximum_cpu_percent"], 125)
        self.assertAlmostEqual(summary["average_cpu_percent"], 1.3556)
        self.assertEqual(summary["maximum_microseconds"], 1250)
        self.assertEqual(summary["histogram_overflow_calls"], 10)

    def test_overflow_percentile_uses_observed_maximum(self):
        histogram = [0] * report.BINS
        histogram[-1] = 1
        summary = report.summarize(
            dict(calls=1, total=600000, overruns=1, last=600000, max=600000),
            histogram,
            160000,
            480000000,
        )
        self.assertEqual(summary["p99_upper_cycles"], 600000)

    def test_rejects_incomplete_histogram_and_zero_budget(self):
        counters = dict(calls=1, total=512, overruns=0, last=512, max=512)
        with self.assertRaises(ValueError):
            report.summarize(counters, [0] * report.BINS, 480000, 480000000)
        with self.assertRaises(ValueError):
            histogram = [1] + [0] * (report.BINS - 1)
            report.summarize(counters, histogram, 0, 480000000)


if __name__ == "__main__":
    unittest.main()
