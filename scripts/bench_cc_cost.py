#!/usr/bin/env python3
"""Main-loop cost of control changes on the Daisy (bench diagnostic).

The Daisy's CCBURST verb runs up to 16 control changes back to back and
reports their cycles (480 MHz). This script times Pan and Pitch, the two
performance trims, on Track 16 (normally empty, so no Voice is edited), then
sets both back to centre. Run it on two images to compare before and after a
change to the control-change path.

Needs the loggers running. Run from the repo root:
    /usr/bin/python3 scripts/bench_cc_cost.py
"""

import os
import statistics
import sys
import time

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "tests", "hil"))

from wavex_target import Daisy  # noqa: E402

TRACK = 15  # Track 16
BURST = 16
REPEATS = 30
PARAMS = {"pan": 0x08, "pitch": 0x09}
MSG_CONTROL_CHANGE = "01"
CENTRE = "0080"  # 32768, little-endian


def measure(daisy, param):
    avgs, peaks = [], []
    for _ in range(REPEATS):
        r = daisy.cmd("CCBURST", param, TRACK, BURST)
        avgs.append(int(r["avg"]))
        peaks.append(int(r["max"]))
        time.sleep(0.05)
    return statistics.median(avgs), max(peaks)


def main():
    daisy = Daisy()
    try:
        for name, param in PARAMS.items():
            avg, peak = measure(daisy, param)
            print(
                f"{name}: median avg={avg:.0f} cycles ({avg / 480:.1f} us)"
                f" max={peak} cycles ({peak / 480:.1f} us)"
                f" over {REPEATS}x{BURST} CCs"
            )
    finally:
        for param in PARAMS.values():
            payload = f"{param:02x}{TRACK:02x}{CENTRE}"
            daisy.cmd("MSG", MSG_CONTROL_CHANGE, payload)
        print("Track 16 pan and pitch reset to centre")


if __name__ == "__main__":
    main()
