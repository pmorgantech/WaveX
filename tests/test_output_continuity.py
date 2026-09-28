"""Detection controls for the physical-output probe analyzer."""

import pathlib
import sys
import unittest

import numpy as np
from scipy.signal import lfilter

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
from check_output_continuity import RATE, analyze, reference  # noqa: E402


class OutputContinuityTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source = reference(4 * RATE)
        filtered = lfilter([0.1, 0.3, 0.4, 0.2], [1], cls.source)
        positions = 12345.3 + np.arange(2 * RATE) * 1.000075
        cls.clean = np.interp(positions, np.arange(len(filtered)), filtered)
        cls.clean *= -0.37
        rng = np.random.default_rng(17)
        cls.clean += rng.normal(0, 0.00001, len(positions))

    def test_clock_drift_filter_gain_polarity_and_noise_are_not_dropouts(self):
        result = analyze(self.source, self.clean)
        self.assertFalse(result["suspect_events"])
        self.assertEqual(result["coarse_bad_windows"], 0)
        self.assertEqual(result["excluded_start_frames"], 4800)
        self.assertEqual(result["excluded_end_frames"], 4800)
        self.assertAlmostEqual(result["clock_drift_ppm"], 75, delta=5)

    def test_one_block_repetition_and_silence_are_detected(self):
        for kind in ("repeat", "silence"):
            with self.subTest(kind=kind):
                corrupted = self.clean.copy()
                if kind == "repeat":
                    corrupted[48000:48048] = corrupted[47952:48000]
                else:
                    corrupted[48000:48048] = 0
                result = analyze(self.source, corrupted)
                self.assertTrue(
                    any(
                        event["start_s"] <= 1.001 and event["end_s"] >= 1.0
                        for event in result["suspect_events"]
                    )
                )

    def test_small_stale_prefix_is_below_detection_bound_for_this_signal(self):
        corrupted = self.clean.copy()
        corrupted[48000:48008] = corrupted[47904:47912]
        result = analyze(self.source, corrupted)
        # Detection depends on the changed sample values, not just duration.
        # Preserve this blind-spot control: a clean report is not a guarantee.
        self.assertFalse(np.array_equal(corrupted, self.clean))
        self.assertFalse(result["suspect_events"])
        self.assertFalse(result["capacity_acceptance"])

    def test_one_block_deletion_changes_sequence_phase(self):
        corrupted = np.r_[self.clean[:48000], self.clean[48048:]]
        result = analyze(self.source, corrupted)
        detected = result["coarse_bad_windows"] or result["suspect_events"]
        self.assertTrue(detected)

    def test_absent_probe_and_clipped_capture_are_rejected(self):
        for invalid in (np.zeros(2 * RATE), np.ones(2 * RATE)):
            with self.assertRaises(ValueError):
                analyze(self.source, invalid)


if __name__ == "__main__":
    unittest.main()
