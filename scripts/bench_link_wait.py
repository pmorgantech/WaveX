#!/usr/bin/env python3
"""Measure inter-MCU link pacing on the Daisy (LINKWAIT) under load.

LINKWAIT reports how long received bytes wait for the Daisy main loop to
pick them up (rx) and how long a queued frame waits for its DMA to start
(tx). This drives ESP32 UI traffic (mode changes and filter-cutoff edits,
each a request/reply over the link) through three phases:

  idle     - no audio work
  stream   - looped SD audition (PumpWavIO refilling every pass)
  loaded   - SD audition plus eight held notes on Track 1

Loads the sample through the browser and binds it to Track 1, replacing
that Track's sound; edits Track 1's filter cutoff and restores it. Needs
the serial loggers running. Run from the repo root:
    /usr/bin/python3 scripts/bench_link_wait.py --label before
"""

import argparse
import json
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/hil"))
from test_load_to_track import _load_and_wait, _open_browser  # noqa: E402
from wavex_target import Daisy, Esp32  # noqa: E402

TRACK = 0
NOTES = list(range(48, 56))  # eight voices
ERROR_KEYS = ("crc", "sync", "seqdrop")
EDIT_FMT = "<HBBhIIIIHHx"  # MSG_SAMPLE_EDIT_SET body


def numeric(state):
    items = state.items()
    return {k: int(v) for k, v in items if str(v).lstrip("-").isdigit()}


def ui_traffic(esp, seconds):
    """Alternates two pages and nudges the filter cutoff back and forth."""
    deadline = time.monotonic() + seconds
    edits = 0
    while time.monotonic() < deadline:
        esp.open_mode("Voice", "Filter")
        for delta in (1, -1, 1, -1):
            esp.enc(delta)
            edits += 1
            time.sleep(0.05)
        esp.open_mode("Play", "Arp")
        time.sleep(0.05)
    return edits


def phase(daisy, esp, name, seconds):
    daisy.cmd("LINKWAIT", "RESET")
    uart0, link0 = numeric(daisy.cmd("UARTSTATS")), esp.link_stats()
    edits = ui_traffic(esp, seconds)
    wait = numeric(daisy.cmd("LINKWAIT"))
    uart1, link1 = numeric(daisy.cmd("UARTSTATS")), esp.link_stats()
    state = daisy.state()
    return {
        "phase": name,
        "seconds": seconds,
        "encoder_edits": edits,
        "linkwait": wait,
        "daisy_rx_frames": uart1["frames"] - uart0["frames"],
        "daisy_errors": {
            k: uart1[k] - uart0[k] for k in ("crc", "sync", "seqdrop", "rxerr")
        },
        "esp_rx_frames": link1["rx"] - link0["rx"],
        "esp_tx_frames": link1["tx"] - link0["tx"],
        "esp_errors": {k: link1[k] - link0[k] for k in ERROR_KEYS},
        "voices": state.get("voices"),
        "streaming": state.get("streaming"),
        "underruns": state.get("underruns"),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--label", required=True)
    parser.add_argument("--seconds", type=float, default=45)
    parser.add_argument("--sample", default="/Drums/Loops/loop15_3.wav.wav")
    args = parser.parse_args()

    daisy, esp = Daisy(), Esp32()
    daisy.peer = esp  # sample edits carry the backend boot nonce
    results = []
    try:
        assert daisy.probe() and esp.probe()
        daisy.cmd("ALLOFF")
        daisy.msg(0x33, struct.pack("<I", 0))  # stop any audition
        esp.home()
        esp.track(TRACK)
        _open_browser(esp, args.sample)
        sample_id = int(_load_and_wait(esp, timeout=40)["lastid"])
        frames = int(daisy.cmd("SAMPLE", sample_id)["frames"])
        # Loop the whole file so the audition streams for the whole run.
        region = (0, frames, 0, frames)  # start, end, loop start, loop end
        body = struct.pack(EDIT_FMT, sample_id, 1, 0, 0, *region, 0, 0)
        daisy.msg(0x3C, body)
        daisy.bind_track(TRACK, sample_id)
        esp.home()

        results.append(phase(daisy, esp, "idle", args.seconds))

        daisy.msg(0x4B, struct.pack("<H", sample_id))
        daisy.wait_state(streaming=1)
        results.append(phase(daisy, esp, "stream", args.seconds))

        for note in NOTES:
            daisy.note(TRACK, note, 100, True)
        results.append(phase(daisy, esp, "loaded", args.seconds))
    finally:
        for note in NOTES:
            daisy.note(TRACK, note, 100, False)
        daisy.msg(0x33, struct.pack("<I", 0))
        esp.home()
        esp.close()
        daisy.close()

    for row in results:
        w = row["linkwait"]
        print(
            f"{args.label} {row['phase']:7s} "
            f"rx n={w['rx_n']} avg={w['rx_avg_us']}us "
            f"max={w['rx_max_us']}us | "
            f"tx n={w['tx_n']} avg={w['tx_avg_us']}us "
            f"max={w['tx_max_us']}us | "
            f"daisy_rx={row['daisy_rx_frames']} esp_rx={row['esp_rx_frames']} "
            f"errors={row['daisy_errors']} {row['esp_errors']} "
            f"voices={row['voices']} streaming={row['streaming']} "
            f"underruns={row['underruns']}"
        )
    stamp = time.strftime("%Y%m%d-%H%M%S")
    out = ROOT / "logs" / f"link-wait-{args.label}-{stamp}.json"
    out.write_text(json.dumps(results, indent=2) + "\n")
    print(json.dumps({"capture": str(out)}))


if __name__ == "__main__":
    main()
