#!/usr/bin/env python3
"""Callback cost of held voices, live-note bursts and Track rebinds (bench).

Measures the 2026-11-25 Daisy fixes on a profiling image: the amp
envelope's double level (steady held voices), first-press live-note
admission (bursts of note-ons), and the HardStop envelope resets (a Track
rebind while its voices sound). Run it once per image and compare the
callback_budget window peaks and averages between images.

Also reports the inter-MCU receive health deltas over the whole run (Daisy
UARTSTATS, ESP32 LINK): under this link load the stall flush must not fire,
so sync errors should stay flat.

Rebinds Track 1 to resident ROM Samples, replacing its sound. Needs the
loggers running. Run from the repo root:
    /usr/bin/python3 scripts/bench_envelope_ab.py --label after
"""

import argparse
import os
import re
import sys
import time

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "tests", "hil"))

from wavex_target import Daisy, Esp32  # noqa: E402

LOG = os.path.join(ROOT, "logs", "daisy.log")
BUDGET = 480_000  # cycles per 48-frame block at 480 MHz
BUDGET_LINE = (
    r"callback_budget: window=(\d+) calls=\d+ budget=\d+"
    r" avg=(\d+) min=\d+ max=(\d+)"
)
BUDGET_RE = re.compile(BUDGET_LINE)
TRACK = 0
HELD = list(range(48, 72))  # 24 notes
BURST = list(range(48, 64))  # 16 notes


def log_size():
    with open(LOG, "rb") as f:
        f.seek(0, 2)
        return f.tell()


def log_since(offset):
    with open(LOG, "rb") as f:
        f.seek(offset)
        return f.read().decode("utf-8", "replace")


def summarize(text, label):
    windows = [
        (int(m.group(1)), int(m.group(2)), int(m.group(3)))
        for m in BUDGET_RE.finditer(text)
    ]
    if not windows:
        print(f"== {label}: no callback_budget windows in the log")
        return
    worst = max(w[2] for w in windows)
    mean_avg = sum(w[1] for w in windows) / len(windows)
    print(f"== {label}: {len(windows)} windows")
    for w, avg, peak in windows:
        print(f"window={w} avg={avg} max={peak}")
    print(
        f"worst max={worst} ({100.0 * worst / BUDGET:.2f}%)"
        f" mean avg={mean_avg:.0f} ({100.0 * mean_avg / BUDGET:.2f}%)"
    )


def phase(label, seconds, body=None):
    start = log_size()
    end = time.monotonic() + seconds
    if body:
        body(end)
    while time.monotonic() < end:
        time.sleep(0.2)
    time.sleep(6)  # let the last 5000-callback window close
    return label, log_since(start)


def numeric(stats):
    out = {}
    for k, v in stats.items():
        try:
            out[k] = int(v)
        except ValueError:
            pass
    return out


def delta(before, after):
    keys = sorted(set(before) & set(after))
    return " ".join(f"{k}={after[k] - before[k]}" for k in keys)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--label", default="image")
    parser.add_argument("--seconds", type=float, default=30)
    parser.add_argument("--rebinds", type=int, default=20)
    args = parser.parse_args()

    esp = Esp32()
    daisy = Daisy()
    daisy.cmd("ALLOFF")
    samples = daisy.samples()
    if len(samples) < 2:
        sys.exit(f"need two resident Samples, have {samples}")
    alt = samples[:2]
    daisy.bind_track(TRACK, alt[0])
    time.sleep(0.5)
    uart0 = numeric(daisy.cmd("UARTSTATS"))
    link0 = esp.link_stats()
    results = []

    results.append(phase("idle", args.seconds / 2))

    def held(end):
        for n in HELD:
            daisy.note(TRACK, n, 100, True)
        voices = daisy.state().get("voices")
        print("held voices:", voices)

    results.append(phase(f"{len(HELD)} held notes", args.seconds, held))
    daisy.cmd("ALLOFF")
    time.sleep(1)

    def bursts(end):
        count = 0
        while time.monotonic() < end:
            for n in BURST:
                daisy.note(TRACK, n, 100, True)
            time.sleep(0.25)
            for n in BURST:
                daisy.note(TRACK, n, 100, False)
            time.sleep(0.25)
            count += 1
        print("bursts:", count)

    results.append(phase("16-note bursts", args.seconds, bursts))
    daisy.cmd("ALLOFF")
    time.sleep(1)

    def rebinds(end):
        done = 0
        for i in range(args.rebinds):
            for n in BURST:
                daisy.note(TRACK, n, 100, True)
            time.sleep(0.4)
            daisy.bind_track(TRACK, alt[(i + 1) % 2])
            time.sleep(0.4)
            daisy.cmd("ALLOFF")
            time.sleep(0.2)
            done += 1
        print("rebinds:", done)

    results.append(phase("rebind with 16 sounding", 5, rebinds))
    daisy.cmd("ALLOFF")

    uart1 = numeric(daisy.cmd("UARTSTATS"))
    link1 = esp.link_stats()
    st = daisy.state()
    esp.close()
    daisy.close()

    print(f"######## {args.label}")
    for label, text in results:
        summarize(text, label)
    print("daisy UARTSTATS delta:", delta(uart0, uart1))
    print("esp32 LINK delta:", delta(link0, link1))
    print("daisy STATE:", st)


if __name__ == "__main__":
    main()
