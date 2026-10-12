#!/usr/bin/env python3
"""Splits a UI mode/tab switch into its parts (bench diagnostic).

For each switch it reports:
  ack    MODE sent -> console ack (UI task took the request)
  shown  ack -> STATE shows the new mode and tab
  data   shown -> the page's own ready key (data back from the Daisy), if any
  render ESP32 render time and navigation-to-first-frame (RENDER verb; only
         in an image built with WAVEX_UI_LATENCY_PROFILE_ENABLED=1)
plus the cost of one bare STATE round trip.

Run from the repo root with both boards up and the loggers running:
    /usr/bin/python3 scripts/bench_page_switch.py [rounds]
"""

import os
import statistics
import sys
import time

HIL_DIR = os.path.join(os.path.dirname(__file__), "..", "tests", "hil")
sys.path.insert(0, HIL_DIR)

from wavex_target import Esp32, TargetError  # noqa: E402

# (mode, tab, ready key the page sets once its Daisy data is back)
SWITCHES = [
    ("Sample", "Samples", None),
    ("Voice", "Voices", "poolready"),
    ("Preset", "Presets", "presetready"),
    ("Sequence", "Steps", "seqready"),
    ("System", "Projects", "projectready"),
    ("Play", "Perform", None),
]
POLL_S = 0.005


def wait(esp, predicate, timeout=10.0):
    deadline = time.monotonic() + timeout
    while True:
        st = esp.state()
        if predicate(st):
            return st
        if time.monotonic() > deadline:
            raise TargetError(f"timeout; last {st}")
        time.sleep(POLL_S)


def render(esp):
    try:
        return {k: int(v) for k, v in esp.cmd("RENDER").items()}
    except TargetError:
        return None


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    esp = Esp32()
    profiled = render(esp) is not None
    rows = {}
    state_rtt = []
    for _ in range(rounds):
        for mode, tab, ready in SWITCHES:
            if profiled:
                esp.cmd("RENDER", "RESET")
            t0 = time.monotonic()
            esp.cmd("MODE", mode, tab)
            t1 = time.monotonic()
            wait(esp, lambda s: s.get("mode") == mode and s.get("tab") == tab)
            t2 = time.monotonic()
            if ready:
                wait(esp, lambda s: s.get(ready) == "1")
            t3 = time.monotonic()
            r = render(esp) if profiled else None
            row = rows.setdefault(f"{mode}>{tab}", [])
            row.append((t1 - t0, t2 - t1, t3 - t2, r))
            s0 = time.monotonic()
            esp.state()
            state_rtt.append(time.monotonic() - s0)

    def ms(values):
        return f"{statistics.median(values) * 1000:6.0f}"

    print(f"STATE round trip median {ms(state_rtt)} ms")
    head = f"{'switch':22s} {'ack':>6s} {'shown':>6s} {'data':>6s}"
    if profiled:
        head += f" {'nav->frame':>10s} {'render':>7s} {'frames':>6s}"
    print(head + "   (median ms)")
    for name, samples in rows.items():
        line = (
            f"{name:22s} {ms([s[0] for s in samples])}"
            f" {ms([s[1] for s in samples])} {ms([s[2] for s in samples])}"
        )
        renders = [s[3] for s in samples if s[3]]
        if renders:
            nav = statistics.median(
                r["transition_us"] / max(r["transitions"], 1) for r in renders
            )
            busy = statistics.median(r["time"] for r in renders)
            frames = statistics.median(r["frames"] for r in renders)
            line += f" {nav / 1000:10.0f} {busy / 1000:7.0f} {frames:6.0f}"
        print(line)
    if not profiled:
        print("(no RENDER verb: for the render columns, flash an image")
        print(" built with WAVEX_UI_LATENCY_PROFILE_ENABLED=1)")
    esp.perform()
    esp.close()


if __name__ == "__main__":
    main()
