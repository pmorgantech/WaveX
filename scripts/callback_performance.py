#!/usr/bin/env python3
"""Evaluate and optionally record the Daisy callback-headroom gate.

The input is a serial capture of one scenario from a persistent QSPI, -O2
profiling build. Everything the row records about the target - core clock,
sample rate, block size, storage layout, optimization level, stream
underruns - is read from the capture, not typed in: the firmware's
``profile_config:`` line and ``audio_callback`` DWT windows are the source
of truth, and the script refuses a capture that lacks them or that spans
more than one serial session / boot (one capture file per scenario).

From roadmap stage 2.S S2 the image also prints one ``seq_context:`` line
per window. When present, the decision band comes from the worse of the
callback maximum and the sequencer context's maximum callback + context
cycles in one period, and any late or skipped block or feedback overflow
blocks the gate (docs/features/sequencer-context.md §8).

Examples:
    scripts/callback_performance.py logs/daisy.log \
        --scenario "8 voices, 24 dB SVF + drive" --voices 8 \
        --features-remaining yes
    scripts/callback_performance.py logs/daisy.log \
        --scenario "8 voices, 24 dB SVF + drive" --voices 8 \
        --features-remaining yes --record "Phase 2 checkpoint"
"""

import argparse
import dataclasses
import datetime as dt
import enum
import pathlib
import re
import subprocess
import sys
from typing import NamedTuple, Optional

ROOT = pathlib.Path(__file__).resolve().parent.parent
REPORT = ROOT / "docs" / "callback-performance-log.md"
MIN_DURATION_S = 600.0

# What the firmware prints (firmware/daisy/src/main.cpp PrintProfilingStats)
# once per profiling window, and scripts/serial_log.py's session marker.
CONFIG_RE = re.compile(
    r"profile_config:\s+core_hz=(?P<core_hz>\d+)\s+"
    r"sample_rate=(?P<sample_rate>\d+)\s+block_size=(?P<block_size>\d+)\s+"
    r"storage=(?P<storage>\S+)\s+opt=(?P<opt>\S+)"
)
WINDOW_RE = re.compile(
    r"audio_callback:\s+calls=(?P<calls>\d+)\s+"
    r"avg_cycles=(?P<avg>\d+)\s+max_cycles=(?P<max>\d+)"
)
WINDOW_SEQUENCE_RE = re.compile(r"\bwindow_seq=(\d+)\b")
# AudioEngine::CheckAndLogUnderruns(): stream-ring starvation episodes,
# reported at most once a second with the count since the last report.
UNDERRUN_RE = re.compile(
    r"Ring buffer underrun .*\((?P<episodes>\d+) in last ~1s\)",
)
SESSION_RE = re.compile(r"^--- connected: |=== BOOT COMPLETE")

# The log table. The header written to / verified in the report and the
# cells format_row() emits come from this one list, in this order.
COLUMNS = (
    ("Date", "---"),
    ("Commit", "---"),
    ("Scenario", "---"),
    ("Voices", "---:"),
    ("Hz/block", "---:"),
    ("Core", "---:"),
    ("Image", "---"),
    ("Duration", "---:"),
    ("Budget cycles", "---:"),
    ("Average cycles", "---:"),
    ("Maximum cycles", "---:"),
    ("Worst headroom", "---:"),
    ("Stream underruns", "---:"),
    ("Callback features left", "---"),
    ("Decision", "---"),
    ("Note", "---"),
)
HEADER = (
    "| " + " | ".join(title for title, _ in COLUMNS) + " |\n"
    "|" + "|".join(align for _, align in COLUMNS) + "|\n"
)


class Target(NamedTuple):
    """The parameters one capture was measured under."""

    core_hz: int
    sample_rate: int
    block_size: int
    storage: str
    opt: str

    @property
    def budget_cycles(self) -> float:
        return self.core_hz * self.block_size / self.sample_rate

    @property
    def image(self) -> str:
        return f"{self.storage} `{self.opt}`"


class BudgetCapture(NamedTuple):
    """Observed inner windows, with explicit gaps and no extrapolation."""

    windows: int
    calls: int
    ge70: int
    ge80: int
    ge90: int
    over: int
    longest: int
    missing_windows: int


def aggregate_budget(rows, target, path):
    if not rows:
        return None
    previous = None
    missing = 0
    for row in rows:
        if row["inner"] != 1 or row["budget"] != int(target.budget_cycles):
            sys.exit(f"{path}: callback_budget boundary/timebase mismatch")
        calls = row["calls"]
        if calls != 5000 or not row["window"]:
            sys.exit(f"{path}: callback_budget is not a complete window")
        keys = ("ge70", "ge80", "ge90", "over")
        counts = [calls] + [row[key] for key in keys]
        if any(a < b for a, b in zip(counts, counts[1:])):
            sys.exit(f"{path}: inconsistent callback_budget counts")
        if not (row["min"] <= row["avg"] <= row["max"]):
            sys.exit(f"{path}: inconsistent callback_budget cycle range")
        if bool(row["over"]) != bool(row["longest"]):
            sys.exit(f"{path}: inconsistent callback_budget overrun streak")
        if previous is not None:
            if row["window"] <= previous:
                sys.exit(f"{path}: duplicate/reversed callback_budget window")
            missing += row["window"] - previous - 1
        previous = row["window"]
    thresholds = ("ge70", "ge80", "ge90", "over")
    return BudgetCapture(
        len(rows),
        sum(row["calls"] for row in rows),
        *(sum(row[key] for row in rows) for key in thresholds),
        max(row["longest"] for row in rows),
        missing,
    )


class ContextCapture(NamedTuple):
    """The sequencer context's windows (roadmap 2.S), aggregated."""

    windows: int
    runs: int
    run_max: int
    period_max: int
    period_runs_max: int
    late: int
    skipped: int
    feedback_high_water: int
    feedback_overflows: int


CONTEXT_KEYS = {
    "window",
    "runs",
    "run_max",
    "period_max",
    "period_runs_max",
    "published",
    "consumed",
    "late",
    "skipped",
    "fb_hw",
    "fb_ovf",
}


def aggregate_context(rows):
    if not rows:
        return None
    return ContextCapture(
        len(rows),
        sum(row["runs"] for row in rows),
        max(row["run_max"] for row in rows),
        max(row["period_max"] for row in rows),
        max(row["period_runs_max"] for row in rows),
        sum(row["late"] for row in rows),
        sum(row["skipped"] for row in rows),
        max(row["fb_hw"] for row in rows),
        sum(row["fb_ovf"] for row in rows),
    )


def context_summary(context, budget_cycles):
    if context is None:
        return "Sequencer context: not in this image (pre-2.S S2)."
    return (
        f"Sequencer context: {context.windows} windows, "
        f"{context.runs} runs; run max={context.run_max}; "
        f"callback + context per period max={context.period_max} "
        f"({100 * context.period_max / budget_cycles:.2f}%), "
        f"runs per period max={context.period_runs_max}; "
        f"late={context.late}, skipped={context.skipped}, "
        f"feedback high-water={context.feedback_high_water}, "
        f"overflows={context.feedback_overflows}."
    )


def budget_summary(budget):
    if budget is None:
        return "Inner callback counts: unavailable in this image/capture."
    return (
        f"Inner callback counts: {budget.windows} windows, "
        f"{budget.calls} calls; "
        f">=70%={budget.ge70}, >=80%={budget.ge80}, >=90%={budget.ge90}, "
        f">100%={budget.over} ({100 * budget.over / budget.calls:.6f}%); "
        f"longest run={budget.longest}, "
        f"missing windows={budget.missing_windows}. "
        "Observed windows only; excludes dispatch/output conversion; "
        "not a DMA continuity check."
    )


class Capture(NamedTuple):
    """One scenario's aggregate over every profiling window in the file."""

    target: Target
    windows: int
    calls: int
    avg_cycles: int
    max_cycles: int
    underruns: int
    budget: Optional[BudgetCapture] = None
    # None means a legacy image: its mutable reporting windows are unqualified.
    missing_windows: Optional[int] = None
    # None before roadmap 2.S S2.
    context: Optional[ContextCapture] = None


@enum.unique
class Decision(enum.Enum):
    """Band of the worst observed callback (performance_monitoring.md)."""

    COMFORTABLE = ("comfortable", True, None)
    STAY = ("stay", True, None)
    REVIEW = (
        "review",
        False,
        "profile/optimize or reduce scope, then re-measure",
    )
    UPGRADE = ("upgrade", False, "activate the backend chip-upgrade path")
    HOLD = (
        "hold",
        False,
        "reduce load or explicitly close further callback scope",
    )

    @property
    def passes(self) -> bool:
        return self.value[1]

    @property
    def blocked_reason(self) -> Optional[str]:
        return self.value[2]

    @classmethod
    def classify(cls, max_pct, features_remaining) -> "Decision":
        if max_pct < 60.0:
            return cls.COMFORTABLE
        if max_pct < 70.0:
            return cls.STAY
        if max_pct < 80.0:
            return cls.REVIEW
        return cls.UPGRADE if features_remaining else cls.HOLD


@dataclasses.dataclass(frozen=True)
class Measurement:
    """A capture plus what the operator asserts about the run."""

    capture: Capture
    scenario: str
    voices: int
    features_remaining: bool
    underruns: int  # from the capture unless backfilled

    @property
    def target(self) -> Target:
        return self.capture.target

    @property
    def duration_s(self) -> float:
        blocks = self.capture.calls
        return blocks * self.target.block_size / self.target.sample_rate

    @property
    def avg_pct(self) -> float:
        return 100.0 * self.capture.avg_cycles / self.target.budget_cycles

    @property
    def band_cycles(self) -> int:
        """The callback maximum, or callback + context per period if worse."""
        context = self.capture.context
        if context is None:
            return self.capture.max_cycles
        return max(self.capture.max_cycles, context.period_max)

    @property
    def max_pct(self) -> float:
        return 100.0 * self.band_cycles / self.target.budget_cycles

    @property
    def headroom_pct(self) -> float:
        return 100.0 - self.max_pct

    @property
    def decision(self) -> Decision:
        return Decision.classify(self.max_pct, self.features_remaining)

    @property
    def blocked_reason(self) -> Optional[str]:
        """Why the gate is blocked, or None when it passes."""
        if self.underruns:
            return "the run reported stream underruns"
        context = self.capture.context
        if context is not None:
            if context.late or context.skipped:
                return "the sequencer context delivered a block late"
            if context.feedback_overflows:
                return "the sequencer feedback queue overflowed"
        return self.decision.blocked_reason


def git(*args):
    return subprocess.run(
        ["git", *args], cwd=ROOT, capture_output=True, text=True, check=True
    ).stdout.strip()


def describe_tree():
    commit = git("rev-parse", "--short", "HEAD")
    dirty = git("status", "--porcelain", "--untracked-files=no") != ""
    return commit + ("+" if dirty else "")


def parse_capture(path) -> Capture:
    target = None
    windows = 0
    total_calls = 0
    weighted_cycles = 0
    max_cycles = 0
    underruns = 0
    budget_rows = []
    context_rows = []
    previous_sequence = None
    sequenced_windows = 0
    missing_windows = 0
    with path.open(errors="replace") as capture:
        for line in capture:
            if "output_probe:" in line:
                sys.exit(
                    f"{path}: output probe is diagnostic only; restore "
                    "WAVEX_PROFILE_OUTPUT_PROBE=OFF for the gate"
                )
            if "callback_detail=1" in line or "callback_peak:" in line:
                sys.exit(
                    f"{path}: detailed callback instrumentation is "
                    "diagnostic only; re-measure with "
                    "WAVEX_PROFILE_CALLBACK_DETAIL=OFF for the gate"
                )
            if windows and SESSION_RE.search(line):
                sys.exit(
                    f"{path}: a second serial session/boot follows the "
                    "profiling windows; capture one scenario per file"
                )
            config = CONFIG_RE.search(line)
            if config:
                seen = Target(
                    int(config.group("core_hz")),
                    int(config.group("sample_rate")),
                    int(config.group("block_size")),
                    config.group("storage"),
                    config.group("opt"),
                )
                if target is None:
                    target = seen
                elif seen != target:
                    sys.exit(
                        f"{path}: profile_config changes mid-capture "
                        f"({target} -> {seen}); capture one scenario per "
                        "file"
                    )
                continue
            if "callback_budget:" in line:
                body = line.split("callback_budget:", 1)[1]
                pairs = re.findall(r"(\w+)=(\d+)", body)
                row = {key: int(value) for key, value in pairs}
                required = {
                    "window",
                    "calls",
                    "budget",
                    "avg",
                    "min",
                    "max",
                    "ge70",
                    "ge80",
                    "ge90",
                    "over",
                    "longest",
                    "inner",
                }
                if set(row) != required or len(pairs) != len(required):
                    sys.exit(f"{path}: malformed callback_budget record")
                budget_rows.append(row)
                continue
            if "seq_context:" in line:
                body = line.split("seq_context:", 1)[1]
                pairs = re.findall(r"(\w+)=(\d+)", body)
                row = {key: int(value) for key, value in pairs}
                if set(row) != CONTEXT_KEYS or len(pairs) != len(CONTEXT_KEYS):
                    sys.exit(f"{path}: malformed seq_context record")
                context_rows.append(row)
                continue
            underrun = UNDERRUN_RE.search(line)
            if underrun:
                underruns += int(underrun.group("episodes"))
                continue
            window = WINDOW_RE.search(line)
            if not window:
                if "audio_callback:" in line:
                    sys.exit(f"{path}: malformed audio_callback record")
                continue
            calls = int(window.group("calls"))
            if calls == 0:
                sys.exit(f"{path}: empty audio_callback record")
            sequence = WINDOW_SEQUENCE_RE.search(line)
            if "window_seq=" in line and sequence is None:
                sys.exit(f"{path}: malformed window_seq")
            if sequence is not None:
                current = int(sequence.group(1))
                if current > 0xFFFFFFFF:
                    sys.exit(f"{path}: invalid window_seq")
                if previous_sequence is not None:
                    advance = (current - previous_sequence) & 0xFFFFFFFF
                    if advance == 0 or advance >= 0x80000000:
                        sys.exit(f"{path}: duplicate/reversed profile window")
                    missing_windows += advance - 1
                previous_sequence = current
                sequenced_windows += 1
            if int(window.group("avg")) > int(window.group("max")):
                sys.exit(f"{path}: inconsistent audio_callback cycle range")
            windows += 1
            total_calls += calls
            weighted_cycles += int(window.group("avg")) * calls
            max_cycles = max(max_cycles, int(window.group("max")))
    if total_calls == 0:
        sys.exit(
            f"{path}: no raw audio_callback DWT records found; build with "
            "WAVEX_PROFILING_ENABLED=ON and capture the profiling output"
        )
    if target is None:
        sys.exit(
            f"{path}: no profile_config line; the capture predates the "
            "firmware that reports its target parameters - rebuild and "
            "re-measure"
        )
    if sequenced_windows not in (0, windows):
        sys.exit(f"{path}: mixed legacy and coherent profile windows")
    return Capture(
        target,
        windows,
        total_calls,
        round(weighted_cycles / total_calls),
        max_cycles,
        underruns,
        aggregate_budget(budget_rows, target, path),
        missing_windows if sequenced_windows else None,
        aggregate_context(context_rows),
    )


def clean_cell(value):
    return " ".join(value.replace("|", "/").split())


def format_row(m: Measurement, date, commit, note):
    target = m.target
    cells = (
        date,
        commit,
        clean_cell(m.scenario),
        str(m.voices),
        f"{target.sample_rate}/{target.block_size}",
        f"{target.core_hz / 1_000_000:g} MHz",
        target.image,
        f"{m.duration_s:.1f}s ({m.capture.windows} windows)",
        f"{target.budget_cycles:.0f}",
        f"{m.capture.avg_cycles} ({m.avg_pct:.1f}%)",
        f"{m.band_cycles} ({m.max_pct:.4f}%)",
        f"{m.headroom_pct:.4f}%",
        str(m.underruns),
        "yes" if m.features_remaining else "no",
        m.decision.name,
        clean_cell(note),
    )
    assert len(cells) == len(COLUMNS)
    return "| " + " | ".join(cells) + " |\n"


def append_row(row):
    text = REPORT.read_text()
    if HEADER not in text:
        sys.exit(
            f"{REPORT} does not contain the table header this script "
            "writes; the columns have diverged"
        )
    stripped = text.rstrip("\n") + "\n"
    if not re.search(r"\n\|[^\n]*\|\n$", stripped):
        sys.exit(f"{REPORT} must end with the performance table")
    REPORT.write_text(stripped + row)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument(
        "capture",
        type=pathlib.Path,
        help="Daisy serial capture of one scenario",
    )
    parser.add_argument(
        "--scenario", required=True, help="worst-case workload exercised"
    )
    parser.add_argument(
        "--voices",
        required=True,
        type=int,
        help="simultaneously active voices",
    )
    parser.add_argument(
        "--features-remaining",
        required=True,
        choices=("yes", "no"),
        help="whether planned callback features remain after this checkpoint",
    )
    parser.add_argument(
        "--record", metavar="NOTE", help="append the result to the project log"
    )
    parser.add_argument(
        "--summary-only",
        action="store_true",
        help=(
            "summarize a short diagnostic capture "
            "without evaluating or recording the gate"
        ),
    )
    backfill = parser.add_argument_group(
        "backfill overrides", "normally taken from the tree or the capture"
    )
    backfill.add_argument("--commit", help="override the commit column")
    backfill.add_argument("--date", help="override the date column")
    backfill.add_argument(
        "--underruns",
        type=int,
        help="override the stream-underrun count read from the capture",
    )
    args = parser.parse_args()

    if args.voices <= 0:
        parser.error("--voices must be positive")
    if args.underruns is not None and args.underruns < 0:
        parser.error("--underruns cannot be negative")
    if not args.capture.is_file():
        parser.error(f"capture does not exist: {args.capture}")

    if args.summary_only and args.record is not None:
        parser.error("--summary-only cannot record a gate result")
    capture = parse_capture(args.capture)
    if capture.target.storage != "qspi":
        parser.error(
            f"capture is from a {capture.target.storage} image; the gate "
            "needs the persistent QSPI build"
        )
    m = Measurement(
        capture,
        args.scenario,
        args.voices,
        args.features_remaining == "yes",
        capture.underruns if args.underruns is None else args.underruns,
    )
    print(budget_summary(capture.budget))
    print(context_summary(capture.context, capture.target.budget_cycles))
    print(
        "Outer window continuity: "
        + (
            "unknown (legacy profiler)."
            if capture.missing_windows is None
            else f"{capture.missing_windows} missing windows."
        )
    )
    if args.summary_only:
        budget = capture.target.budget_cycles
        callback_pct = 100.0 * capture.max_cycles / budget
        print(
            f"Outer callback: calls={capture.calls} mean={capture.avg_cycles} "
            f"max={capture.max_cycles} cycles "
            f"({callback_pct:.4f}% of budget)."
        )
        print("Diagnostic summary only; no capacity/soak acceptance.")
        return 0
    if capture.missing_windows is None or capture.missing_windows:
        parser.error("the gate requires coherent, consecutive outer windows")
    if capture.budget is not None and capture.budget.missing_windows:
        parser.error("the gate requires consecutive inner windows")
    if m.duration_s < MIN_DURATION_S:
        parser.error(
            f"capture covers only {m.duration_s:.1f}s of profiled "
            f"callbacks; the gate requires at least {MIN_DURATION_S:.0f}s"
        )

    row = format_row(
        m,
        args.date or dt.date.today().isoformat(),
        args.commit or describe_tree(),
        args.record or "",
    )
    sys.stdout.write(row)
    if args.record is not None:
        append_row(row)
        print(f"recorded in {REPORT.relative_to(ROOT)}")

    if m.blocked_reason is not None:
        print(f"gate blocked: {m.blocked_reason}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
