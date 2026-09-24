#!/usr/bin/env python3
"""Measure root-menu and Settings redraws on an ESP32 UI profiling image.

Requires the existing serial logger. Exercises navigation and Edit/Done only;
does not change setting values. RENDER measures refresh work, not physical
touch latency or panel tearing. Flashing remains a separate operation.
"""

import argparse
import hashlib
import json
import re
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
    parser.add_argument(
        "--cycles",
        type=int,
        default=0,
        help="Repeat transition cycles instead of the idle/edit tour",
    )
    parser.add_argument(
        "--workload", default="idle", help="Externally prepared workload"
    )
    parser.add_argument(
        "--touch-tabs",
        action="store_true",
        help="Switch header tabs through synthetic touch",
    )
    parser.add_argument(
        "--verify-scanout",
        action="store_true",
        help="Compare native scanout with the UI after each measurement",
    )
    args = parser.parse_args()
    valid_count = args.count >= 2 and args.count % 2 == 0
    valid_run = args.seconds >= 1 and valid_count and args.cycles >= 0
    if args.out.exists() or not valid_run:
        parser.error("need new output, seconds>=1, even count>=2, cycles>=0")
    record = {
        "result": "incomplete",
        "image_sha256": hashlib.sha256(args.image.read_bytes()).hexdigest(),
        "seconds": args.seconds,
        "count": args.count,
        "cycles": args.cycles,
        "workload": args.workload,
        "touch_tabs": args.touch_tabs,
        "verify_scanout": args.verify_scanout,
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
        if args.verify_scanout:
            stats["scanout_mismatches"] = int(
                esp.cmd("SCANOUT", "VERIFY", timeout=30)["mismatches"]
            )
        with log.open("rb") as source:
            source.seek(start)
            phase_log = args.out.with_name(args.out.stem + "-" + name + ".log")
            raw = source.read()
            phase_log.write_bytes(raw)
        entries = []
        pattern = (
            r"UI_ENTRY: scope=(\w+) page=(.*?) us=(\d+) "
            r"internal=(\d+) psram=(\d+) stack=(\d+) task=(\S+)"
        )
        for match in re.finditer(pattern, raw.decode(errors="replace")):
            scope, page, us, internal, psram, stack, task = match.groups()
            entries.append(
                {
                    "scope": scope,
                    "page": page,
                    "us": int(us),
                    "internal": int(internal),
                    "psram": int(psram),
                    "stack": int(stack),
                    "task": task,
                }
            )
        record["phases"].append({"name": name, **stats, "entries": entries})
        args.out.write_text(json.dumps(record, indent=2) + "\n")
        print(json.dumps(record["phases"][-1]), flush=True)
        if args.verify_scanout and stats["scanout_mismatches"]:
            raise RuntimeError("native scanout differs from rotated UI")

    def repeated(action):
        for _ in range(args.count):
            action()
            time.sleep(0.25)

    def switch_tab(tab):
        if not args.touch_tabs:
            esp.page("TAB", tab)
            return
        state = esp.state()
        for index in range(8):
            if state.get(f"tab{index}") == tab:
                point = state[f"tab{index}xy"]
                esp.tap(*(int(value) for value in point.split(",")))
                esp.wait_state(tab=tab)
                return
        raise RuntimeError(f"missing tab: {tab}")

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
        if args.cycles:
            esp.open_menu("Settings")
            time.sleep(0.5)
            for cycle in range(args.cycles):
                for tab in ("MIDI", "System", "Display"):
                    name = f"cycle{cycle:02d}-{tab.lower()}"
                    capture(name, lambda tab=tab: switch_tab(tab))
                capture(f"cycle{cycle:02d}-root", esp.home)
                name = f"cycle{cycle:02d}-settings"
                capture(name, lambda: esp.open_menu("Settings"))
            esp.home()
            record["final_state"] = esp.wait_state(page="Main_Menu")
            record["result"] = "passed"
            return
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
            capture(phase + "-entry", lambda tab=tab: switch_tab(tab))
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
