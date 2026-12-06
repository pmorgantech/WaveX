#!/usr/bin/env python3
"""Measure the callback cost of sequencer transport play/stop.

Each play runs SequencerTransport::ApplyTransport and
SequencerScheduler::Start in the audio callback; each stop runs
ApplyTransport again. This toggles transport for a fixed time and compares
callback_budget windows against an idle phase on the same image. Eight
Tracks hold a step-0 trigger so Start reschedules real rows.

Needs a profiling image and the Daisy serial logger. Run from the repo root:
    /usr/bin/python3 scripts/bench_transport_start.py --label before
"""

import argparse
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(__file__))
from bench_envelope_ab import phase, summarize  # noqa: E402
from wavex_target import Daisy  # noqa: E402

TRACKS = range(8)
LENGTH = 4
TEMPO_X100 = 12000


def transport(daisy, play):
    body = struct.pack("<BBBBHH", int(play), 0, 0, 0, TEMPO_X100, 0)
    daisy.msg(0x50, body)


def op(daisy, code, track=0, step=0, value8=0, value16=0, value_s16=0):
    fields = (code, track, step, value8, value16, value_s16)
    body = struct.pack("<BBBBHh", *fields)
    daisy.msg(0x51, body)


def pattern(daisy):
    """Step 0 on Tracks 0-7, note lane 0; every other row muted."""
    transport(daisy, False)
    op(daisy, 5, value16=LENGTH)
    op(daisy, 7, value8=60)
    for track in range(16):
        on_track = track in TRACKS
        op(daisy, 4, track, value8=int(on_track))
        for step in range(LENGTH):
            on = int(on_track and step == 0)
            op(daisy, 0, track, step, on, 100)
            lane = (60 | 100 << 8) if on else 60
            op(daisy, 14, track, step, 0, lane, 24)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--label", default="image")
    parser.add_argument("--seconds", type=float, default=40)
    parser.add_argument("--period", type=float, default=0.2)
    args = parser.parse_args()

    daisy = Daisy()
    toggles = 0
    try:
        daisy.cmd("ALLOFF")
        pattern(daisy)
        time.sleep(1)
        idle = phase("idle", args.seconds / 2)

        def toggle(end):
            nonlocal toggles
            while time.monotonic() < end:
                transport(daisy, True)
                time.sleep(args.period / 2)
                transport(daisy, False)
                time.sleep(args.period / 2)
                toggles += 1

        play_stop = phase("play/stop", args.seconds, toggle)
    finally:
        transport(daisy, False)
        daisy.cmd("ALLOFF")
        daisy.close()

    print(f"{args.label}: {toggles} play/stop cycles")
    for label, text in (idle, play_stop):
        summarize(text, label)


if __name__ == "__main__":
    main()
