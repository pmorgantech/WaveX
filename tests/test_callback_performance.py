"""Boundary coverage for the hardware callback-headroom report."""

import pathlib
import sys
import tempfile
import unittest

sys.path.insert(
    0, str(pathlib.Path(__file__).resolve().parents[1] / "scripts")
)  # noqa: E501
import callback_performance  # noqa: E402

Decision = callback_performance.Decision
Measurement = callback_performance.Measurement
parse_capture = callback_performance.parse_capture


class DecisionTest(unittest.TestCase):
    def test_documented_bands_keep_their_names_and_gate_behavior(self):
        cases = (
            (59.99, True, "COMFORTABLE", True),
            (60.0, True, "STAY", True),
            (69.99, True, "STAY", True),
            (70.0, True, "REVIEW", False),
            (79.99, True, "REVIEW", False),
            (80.0, True, "UPGRADE", False),
            (80.0, False, "HOLD", False),
        )
        for percent, remaining, name, passes in cases:
            with self.subTest(percent=percent, remaining=remaining):
                decision = Decision.classify(percent, remaining)
                self.assertEqual(decision.name, name)
                self.assertEqual(decision.passes, passes)
                self.assertEqual(decision.blocked_reason is None, passes)


class CaptureTest(unittest.TestCase):
    def test_output_probe_is_never_capacity_acceptance(self):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "capture.log"
            path.write_text("output_probe: seed=1831565813 channel=0\n")
            with self.assertRaisesRegex(SystemExit, "diagnostic only"):
                parse_capture(path)

    def test_diagnostic_images_cannot_be_recorded_as_acceptance_evidence(self):
        config = (
            "profile_config: core_hz=480000000 sample_rate=48000 "
            "block_size=48 storage=qspi opt=-O2 link=UART"
        )
        window = "audio_callback: calls=5000 avg_cycles=100 max_cycles=200\n"
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "capture.log"
            markers = (" callback_detail=1\n", "\ncallback_peak: window=1\n")
            for marker in markers:
                path.write_text(config + marker + window)
                with self.subTest(marker=marker):
                    with self.assertRaisesRegex(SystemExit, "diagnostic only"):
                        parse_capture(path)
            for marker in ("\n", " callback_detail=0\n"):
                path.write_text(config + marker + window)
                self.assertEqual(parse_capture(path).max_cycles, 200)


class BudgetCaptureTest(unittest.TestCase):
    config = (
        "profile_config: core_hz=480000000 sample_rate=48000 "
        "block_size=48 storage=qspi opt=-O2 callback_detail=0\n"
    )
    outer = "audio_callback: calls=5000 avg_cycles=300000 max_cycles=600000\n"

    def row(self, window=1, **changes):
        values = dict(
            window=window,
            calls=5000,
            budget=480000,
            avg=299000,
            min=100000,
            max=590000,
            ge70=100,
            ge80=20,
            ge90=10,
            over=3,
            longest=2,
            inner=1,
        )
        values.update(changes)
        return (
            "callback_budget: "
            + " ".join(f"{key}={value}" for key, value in values.items())
            + "\n"
        )

    def parse(self, *rows):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "capture.log"
            path.write_text(self.config + self.outer + "".join(rows))
            return parse_capture(path)

    def test_old_images_remain_readable_without_inventing_counts(self):
        capture = self.parse()
        self.assertIsNone(capture.budget)
        self.assertEqual(capture.max_cycles, 600000)
        self.assertIsNone(capture.missing_windows)

    def test_coherent_window_gaps_rollover_and_bad_records(self):
        def outer(sequence):
            return self.outer.rstrip() + f" window_seq={sequence}\n"

        def parse(rows):
            with tempfile.TemporaryDirectory() as directory:
                path = pathlib.Path(directory) / "capture.log"
                path.write_text(self.config + "".join(rows))
                return parse_capture(path)

        self.assertEqual(parse([outer(7), outer(10)]).missing_windows, 2)
        self.assertEqual(
            parse([outer(0xFFFFFFFF), outer(0), outer(1)]).missing_windows, 0
        )
        for rows in (
            [outer(2), outer(2)],
            [outer(2), outer(1)],
            [outer(2), self.outer],
            [outer("broken")],
            [outer(0x100000000)],
            ["audio_callback: calls=5000 avg_cycles=100\n"],
        ):
            with self.subTest(rows=rows):
                with self.assertRaises(SystemExit):
                    parse(rows)

    def test_inner_counts_never_replace_the_outer_gate_peak(self):
        capture = self.parse(self.row(), self.row(2, over=1, longest=1))
        self.assertEqual(capture.max_cycles, 600000)
        self.assertEqual(capture.budget.calls, 10000)
        self.assertEqual(capture.budget.over, 4)
        self.assertEqual(capture.budget.longest, 2)
        self.assertEqual(capture.budget.ge90, 20)
        self.assertEqual(capture.budget.missing_windows, 0)

    def test_missing_windows_are_reported_without_extrapolation(self):
        capture = self.parse(self.row(7), self.row(10, longest=6000))
        self.assertEqual(capture.budget.windows, 2)
        self.assertEqual(capture.budget.calls, 10000)
        self.assertEqual(capture.budget.missing_windows, 2)
        # A streak can include a prefix from an earlier/unobserved window.
        self.assertEqual(capture.budget.longest, 6000)

    def test_repeated_or_reversed_window_ids_cannot_double_count(self):
        for second in (1, 2):
            with self.subTest(second=second):
                with self.assertRaisesRegex(SystemExit, "duplicate/reversed"):
                    self.parse(self.row(2), self.row(second))

    def test_wrong_timebase_or_boundary_is_rejected(self):
        for changes in (dict(budget=960000), dict(inner=0)):
            with self.subTest(changes=changes):
                with self.assertRaisesRegex(SystemExit, "boundary/timebase"):
                    self.parse(self.row(**changes))

    def test_incomplete_or_inconsistent_records_are_rejected(self):
        for changes in (
            dict(calls=0),
            dict(window=0),
            dict(ge70=5001),
            dict(ge90=21),
            dict(over=11),
            dict(avg=99999),
            dict(longest=0),
            dict(over=0),
        ):
            with self.subTest(changes=changes):
                with self.assertRaises(SystemExit):
                    self.parse(self.row(**changes))
        for broken in (
            "callback_budget: window=1\n",
            self.row().rstrip() + " inner=1\n",
        ):
            with self.assertRaisesRegex(SystemExit, "malformed"):
                self.parse(broken)


class ContextCaptureTest(unittest.TestCase):
    """Roadmap 2.S S2: the gate counts callback + sequencer context."""

    config = BudgetCaptureTest.config
    outer = "audio_callback: calls=5000 avg_cycles=200000 max_cycles=300000\n"

    def row(self, window=1, **changes):
        values = dict(
            window=window,
            runs=5000,
            run_max=4000,
            period_max=290000,
            period_runs_max=1,
            published=5000,
            consumed=5000,
            late=0,
            skipped=0,
            fb_hw=0,
            fb_ovf=0,
        )
        values.update(changes)
        return (
            "seq_context: "
            + " ".join(f"{key}={value}" for key, value in values.items())
            + "\n"
        )

    def measure(self, *rows):
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "capture.log"
            path.write_text(self.config + self.outer + "".join(rows))
            return Measurement(parse_capture(path), "s", 8, True, 0)

    def test_older_images_keep_the_callback_band(self):
        m = self.measure()
        self.assertIsNone(m.capture.context)
        self.assertEqual(m.band_cycles, 300000)

    def test_band_is_the_worse_of_callback_and_period(self):
        m = self.measure(self.row(), self.row(2, period_max=340000))
        self.assertEqual(m.capture.context.windows, 2)
        self.assertEqual(m.capture.context.runs, 10000)
        self.assertEqual(m.band_cycles, 340000)
        self.assertEqual(m.decision.name, "REVIEW")
        self.assertEqual(self.measure(self.row()).band_cycles, 300000)

    def test_late_skipped_or_overflow_blocks_the_gate(self):
        self.assertIsNone(self.measure(self.row()).blocked_reason)
        for changes in (dict(late=1), dict(skipped=2), dict(fb_ovf=1)):
            with self.subTest(changes=changes):
                m = self.measure(self.row(), self.row(2, **changes))
                self.assertIsNotNone(m.blocked_reason)

    def test_malformed_record_is_rejected(self):
        for broken in (
            "seq_context: window=1 runs=3\n",
            self.row().rstrip() + " extra=1\n",
        ):
            with self.subTest(broken=broken):
                with self.assertRaisesRegex(SystemExit, "malformed"):
                    self.measure(broken)


if __name__ == "__main__":
    unittest.main()
