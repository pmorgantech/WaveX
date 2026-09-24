#!/usr/bin/env python3
"""Measure root-menu and Settings redraws on an ESP32 UI profiling image.

Requires the existing serial logger. Exercises navigation and Edit/Done only;
does not change setting values. RENDER measures refresh work, not physical
touch latency or panel tearing. Flashing remains a separate operation.
"""

import argparse
import hashlib
import json
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/hil"))
from wavex_target import Esp32  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument(
        "--image", required=True, type=Path, help="Flashed ESP32 binary"
    )
    parser.add_argument("--seconds", type=float, default=5)
    parser.add_argument("--count", type=int, default=10)
    args = parser.parse_args()
    valid_count = args.count >= 2 and args.count % 2 == 0
    if args.out.exists() or args.seconds < 1 or not valid_count:
        parser.error("require new output, seconds >=1 and even count >=2")
    record = {
        "result": "incomplete",
        "image_sha256": hashlib.sha256(args.image.read_bytes()).hexdigest(),
        "seconds": args.seconds,
        "count": args.count,
        "phases": [],
    }
    args.out.parent.mkdir(parents=True, exist_ok=True)
    esp = Esp32()

    def capture(name, work):
        log = ROOT / "logs/esp32.log"
        start = log.stat().st_size
        esp.cmd("RENDER", "RESET")
        work()
        time.sleep(0.4)  # include the final submitted refresh
        stats = {k: int(v) for k, v in esp.cmd("RENDER").items()}
        stats["mean_refresh_us"] = stats["time"] / max(1, stats["frames"])
        record["phases"].append({"name": name, **stats})
        with log.open("rb") as source:
            source.seek(start)
            phase_log = args.out.with_name(args.out.stem + "-" + name + ".log")
            phase_log.write_bytes(source.read())
        args.out.write_text(json.dumps(record, indent=2) + "\n")
        print(json.dumps(record["phases"][-1]), flush=True)

    def repeated(action):
        for _ in range(args.count):
            action()
            time.sleep(0.25)

    try:
        for _ in range(5):
            if esp.probe():
                break
            time.sleep(0.5)
        else:
            raise RuntimeError("ESP32 debug console did not become ready")
        esp.cmd("RENDER")  # fail before navigation if profiling is unavailable
        record["initial_state"] = esp.state()
        esp.home()
        esp.wait_state(page="Main_Menu")
        time.sleep(1)
        capture("root-idle", lambda: time.sleep(args.seconds))
        capture("root-selection", lambda: repeated(lambda: esp.enc(1)))
        capture("settings-entry", lambda: esp.open_menu("Settings"))
        time.sleep(1)
        capture("display-idle", lambda: time.sleep(args.seconds))

        def edit_modes():
            repeated(lambda: esp.key("SELECT"))

        capture("display-edit-mode", edit_modes)
        for tab in ("MIDI", "System", "Display"):
            phase = tab.lower() + "-tab"
            capture(phase + "-entry", lambda tab=tab: esp.page("TAB", tab))
            time.sleep(1)
            capture(phase + "-idle", lambda: time.sleep(args.seconds))
        capture("root-return", esp.home)
        record["final_state"] = esp.wait_state(page="Main_Menu")
        record["result"] = "passed"
    finally:
        esp.close()
        args.out.write_text(json.dumps(record, indent=2) + "\n")


if __name__ == "__main__":
    main()
