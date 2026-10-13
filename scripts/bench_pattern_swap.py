#!/usr/bin/env python3
"""Callback cost of Pattern publication (bench diagnostic).

Plays one Pattern for QUIET_S seconds with no launches (baseline windows),
then launches Pattern slots 1 and 2 alternately while playing. Compare the
owned-pointer implementation with the historical whole-Pattern copy. Prints
each
5000-callback window's peak callback and its seq_commit stage.

Needs the Daisy detail-profiling image (WAVEX_PROFILE_CALLBACK_DETAIL=ON,
e.g. `make BUILD_DIR=build-profile-detail flash-auto` in firmware/daisy)
and the loggers running. Creates slots 1 and 2 if they are empty. Run from
the repo root:
    /usr/bin/python3 scripts/bench_pattern_swap.py
"""

import os
import re
import sys
import time

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "tests", "hil"))

from wavex_target import Esp32  # noqa: E402

LOG = os.path.join(ROOT, "logs", "daisy.log")
QUIET_S = 30
LAUNCHES = 40
BUDGET = 480_000  # cycles per 48-frame block at 480 MHz
PEAK = r"callback_peak: window=(\d+) block=\d+ total_cycles=(\d+)"
PEAK_RE = re.compile(PEAK)
STAGE = r"peak_stage: window=(\d+) name=(\w+) cycles=(\d+) calls=(\d+)"
STAGE_RE = re.compile(STAGE)


def log_size():
    with open(LOG, "rb") as f:
        f.seek(0, 2)
        return f.tell()


def log_since(offset):
    with open(LOG, "rb") as f:
        f.seek(offset)
        return f.read().decode("utf-8", "replace")


def ensure_slot(esp, slot, name, key):
    esp.page("SLOT", slot)
    st = esp.wait_state(slot=slot, slotready=1)
    if st.get("slotused") == "1":
        return
    esp.page("NAME", name)
    esp.softkey(key)
    esp.wait_state(slot=slot, slotready=1, slotused=1, timeout=10)


def summarize(text, label):
    peaks = {}
    for m in PEAK_RE.finditer(text):
        peaks[int(m.group(1))] = {"total": int(m.group(2))}
    stages = ("seq_commit", "seq_exchange", "seq_tick")
    for m in STAGE_RE.finditer(text):
        w = int(m.group(1))
        if w in peaks and m.group(2) in stages:
            peaks[w][m.group(2)] = (int(m.group(3)), int(m.group(4)))
    print(f"== {label}: {len(peaks)} windows")
    for w, p in sorted(peaks.items()):
        commit = p.get("seq_commit", (0, 0))
        share = 100.0 * p["total"] / BUDGET
        exchange = p.get("seq_exchange", (0, 0))[0]
        tick = p.get("seq_tick", (0, 0))[0]
        print(
            f"window={w} total={p['total']} ({share:.1f}%)"
            f" seq_commit cycles={commit[0]} calls={commit[1]}"
            f" seq_exchange={exchange} seq_tick={tick}"
        )


def main():
    esp = Esp32()
    esp.open_mode("Sequence", "Patterns")
    if esp.state().get("shift") == "1":
        esp.key("SHIFT")
        esp.wait_state(shift=0)
    esp.wait_state(slotready=1)
    ensure_slot(esp, 1, "Swap A", "Create")
    ensure_slot(esp, 2, "Swap B", "Copy active")

    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    if esp.state().get("seqplaying") != "1":
        esp.softkey("Play")
        esp.wait_state(seqplaying=1)

    start = log_size()
    time.sleep(QUIET_S)
    quiet = log_since(start)

    start = log_size()
    esp.open_mode("Sequence", "Patterns")
    esp.wait_state(slotready=1)
    target = 1
    done = 0
    for _ in range(LAUNCHES):
        target = 2 if target == 1 else 1
        esp.page("SLOT", target)
        esp.wait_state(slot=target, slotready=1)
        esp.softkey("Launch")
        try:
            esp.wait_state(slotactive=target, slotready=1, timeout=8)
            done += 1
        except Exception as error:  # noqa: BLE001
            print("launch", target, "not confirmed:", error)
        time.sleep(0.5)
    time.sleep(6)  # let the last 5000-callback window close
    swapping = log_since(start)

    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    if esp.state().get("seqplaying") == "1":
        esp.softkey("Stop")
    esp.close()

    print(f"launches confirmed: {done}/{LAUNCHES}")
    summarize(quiet, "playing, no launches")
    summarize(swapping, "playing, launching slots 1/2")


if __name__ == "__main__":
    main()
