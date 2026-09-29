#!/usr/bin/env python3
"""Reject QSPI images whose selected callback bodies escaped CPU SRAM."""
import argparse
import fnmatch
import re
import subprocess
from pathlib import Path


def check(symbols: str, linker: str) -> int:
    addresses = {}
    functions = []
    for line in symbols.splitlines():
        fields = line.split()
        if len(fields) == 3:
            address, _, name = fields
        elif len(fields) == 4:
            address, _, kind, name = fields
            if kind.lower() in ("t", "w"):
                functions.append((int(address, 16), name))
        else:
            continue
        addresses[name] = int(address, 16)
    start = addresses["__wavex_callback_start__"]
    end = addresses["__wavex_callback_end__"]
    if not (0x30008000 <= start < end <= 0x30048000):
        raise ValueError("callback section is outside CPU D2 SRAM")
    if start % 32 or end % 32 or end - start > 32768:
        raise ValueError("callback section alignment/budget violation")
    section = linker.split(".wavex_callback_text :", 1)[1]
    section = section.split("} > RAM_D2", 1)[0]
    selectors = re.findall(r"\*\(\.text\.([^)]*)\)", section)
    if not selectors:
        raise ValueError("no callback input-section selectors")
    live = set()
    selected = set()
    for address, name in functions:
        # Linker-generated long-branch stubs stay with their callers; their
        # targets, not the veneer addresses, are the selected function bodies.
        if name.endswith("_veneer"):
            continue
        matches = (fnmatch.fnmatchcase(name, p) for p in selectors)
        if not any(matches):
            continue
        if not start <= address < end:
            raise ValueError(
                f"selected callback body outside SRAM: {name} @ {address:#x}"
            )
        selected.add(address)
        live_batch = "12VoiceManager12TriggerBatchI" in name
        if live_batch and "LiveNoteRuntime" in name:
            live.add(address)
    if len(live) != 2:
        message = f"expected both live-admission bodies; found {len(live)}"
        raise ValueError(message)
    return len(selected)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nm", required=True)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--linker", required=True)
    args = parser.parse_args()
    symbols = subprocess.check_output(
        [args.nm, "--defined-only", "-S", args.elf], text=True
    )
    count = check(symbols, Path(args.linker).read_text())
    print(f"Callback SRAM placement verified: {count} unique function bodies")


if __name__ == "__main__":
    main()
