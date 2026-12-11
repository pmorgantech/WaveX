#!/usr/bin/env python3
"""Callback cost of the worst-case Pattern row copies (bench diagnostic).

After a Pattern launch the edit mirror is empty, so the first track-scoped
edit on a Track copies its whole 64-step row (SyncPendingTrack), and the
next step boundary copies every dirty row back (CommitPendingPattern). The
Daisy's SEQBURST verb queues one such edit for all 16 Tracks back to back,
so one callback drains the lot: 16 row syncs, then 16 row commits.

Four phases while playing: no edits (baseline), launches alone, launches
each followed by a SEQBURST of TRACK_MUTE enabled=1 (no audible change; the
row is still copied and committed), and launches each followed by a SEQBURST
of CLEAR_TRACK (every row zero-filled in the mirror and again at commit; it
empties bench slots 1 and 2). Prints each 5000-callback window's peak
callback and its sequencer stages.

Needs the loggers running and a Daisy image with profiling enabled. The
detail-profiling image (WAVEX_PROFILE_CALLBACK_DETAIL=ON, e.g. `make
BUILD_DIR=build-profile-detail flash-auto` in firmware/daisy) adds the
seq_mirror/seq_commit stages; without it only the callback_budget window
peaks print.
Creates Pattern slots 1 and 2 if they are empty. Run from the repo root:
    /usr/bin/python3 scripts/bench_row_sync.py
"""

import os
import re
import sys
import time

ROOT = os.path.join(os.path.dirname(__file__), "..")
sys.path.insert(0, os.path.join(ROOT, "tests", "hil"))

from wavex_target import Daisy, Esp32  # noqa: E402

LOG = os.path.join(ROOT, "logs", "daisy.log")
QUIET_S = 30
LAUNCHES = 40
SEQ_OP_TRACK_MUTE = 4
SEQ_OP_CLEAR_TRACK = 10
BUDGET = 480_000  # cycles per 48-frame block at 480 MHz
PEAK = r"callback_peak: window=(\d+) block=\d+ total_cycles=(\d+)"
PEAK_RE = re.compile(PEAK)
STAGE = r"peak_stage: window=(\d+) name=(\w+) cycles=(\d+) calls=(\d+)"
STAGE_RE = re.compile(STAGE)
STAGES = ("seq_commands", "seq_mirror", "seq_commit", "seq_tick")
# Every profiling image prints this per 5000-callback window.
BUDGET_LINE = (
    r"callback_budget: window=(\d+) calls=\d+ budget=\d+"
    r" avg=(\d+) min=\d+ max=(\d+)"
)
BUDGET_RE = re.compile(BUDGET_LINE)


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
    for m in BUDGET_RE.finditer(text):
        w = int(m.group(1))
        peaks[w] = {"total": int(m.group(3)), "avg": int(m.group(2))}
    for m in PEAK_RE.finditer(text):
        peaks[int(m.group(1))] = {"total": int(m.group(2))}
    for m in STAGE_RE.finditer(text):
        w = int(m.group(1))
        if w in peaks and m.group(2) in STAGES:
            peaks[w][m.group(2)] = (int(m.group(3)), int(m.group(4)))
    if not peaks:
        print(f"== {label}: no profiling windows in the log")
        return
    print(f"== {label}: {len(peaks)} windows")
    worst = 0
    for w, p in sorted(peaks.items()):
        worst = max(worst, p["total"])
        share = 100.0 * p["total"] / BUDGET
        stages = " ".join(f"{s}={p[s][0]}/{p[s][1]}" for s in STAGES if s in p)
        avg = f" avg={p['avg']}" if "avg" in p else ""
        print(f"window={w} max={p['total']} ({share:.1f}%){avg} {stages}")
    if peaks:
        print(f"worst total={worst} ({100.0 * worst / BUDGET:.2f}%)")


def launches(esp, daisy, burst_op=None):
    target, done = 1, 0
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
        if burst_op is not None:
            time.sleep(0.2)
            daisy.cmd("SEQBURST", burst_op, 1)
        time.sleep(0.5)
    time.sleep(6)  # let the last 5000-callback window close
    return done


def main():
    esp = Esp32()
    daisy = Daisy()
    esp.open_mode("Sequence", "Patterns")
    if esp.state().get("shift") == "1":
        esp.key("SHIFT")
        esp.wait_state(shift=0)
    esp.wait_state(slotready=1)
    ensure_slot(esp, 1, "Sync A", "Create")
    ensure_slot(esp, 2, "Sync B", "Copy active")

    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    if esp.state().get("seqplaying") != "1":
        esp.softkey("Play")
        esp.wait_state(seqplaying=1)

    start = log_size()
    time.sleep(QUIET_S)
    quiet = log_since(start)

    esp.open_mode("Sequence", "Patterns")
    esp.wait_state(slotready=1)
    start = log_size()
    plain = launches(esp, daisy)
    launching = log_since(start)
    start = log_size()
    bursts = launches(esp, daisy, SEQ_OP_TRACK_MUTE)
    bursting = log_since(start)
    start = log_size()
    clears = launches(esp, daisy, SEQ_OP_CLEAR_TRACK)
    clearing = log_since(start)

    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    if esp.state().get("seqplaying") == "1":
        esp.softkey("Stop")
    esp.close()
    daisy.close()

    print(
        f"launches confirmed: {plain}/{LAUNCHES}, {bursts}/{LAUNCHES},"
        f" {clears}/{LAUNCHES}"
    )
    summarize(quiet, "playing, no edits")
    summarize(launching, "playing, launching slots 1/2")
    summarize(bursting, "playing, launch then 16-Track mute SEQBURST")
    summarize(clearing, "playing, launch then 16-Track clear SEQBURST")


if __name__ == "__main__":
    main()
