#!/usr/bin/env python3
"""Reject QSPI images whose selected callback bodies escaped CPU SRAM."""
import argparse
import fnmatch
import re
import subprocess
from pathlib import Path


def check(
    symbols: str,
    linker: str,
    raw_dsp_bench: bool = False,
    raw_dsp_addback: int = 0,
) -> int:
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
    if not raw_dsp_bench and len(live) != 2:
        message = f"expected both live-admission bodies; found {len(live)}"
        raise ValueError(message)
    if raw_dsp_bench:
        if live:
            raise ValueError("raw DSP image contains live-note admission")
        # Fail closed if a later source-list change accidentally reconnects the
        # experiment to the production engine/control/storage startup path.
        forbidden = (
            "SequencerTransport",
            "SequencerScheduler",
            "NoteEventQueue",
            "Uart",
            "UART",
            "SdSdio",
            "PumpWavIO",
            "LinkSend",
            "LinkInit",
            "TransmitInternal",
            "ReceiveInternal",
            "PrintLine",
            "f_mount",
        )
        permitted = []
        if raw_dsp_addback & 3:
            permitted += ["SequencerTransport", "SequencerScheduler"]
        if raw_dsp_addback & 12:
            permitted += ["Uart", "UART", "LinkSend", "LinkInit", "PrintLine"]
        if raw_dsp_addback & 32:
            permitted += ["SdSdio", "f_mount", "PrintLine"]
        forbidden = tuple(set(forbidden).difference(permitted))
        if not raw_dsp_addback & 4:
            # The full UART pump can restart RX even without UartLinkStart.
            # TX-only experiments must link only the dedicated TX pump.
            forbidden += (
                "UartLinkProcess",
                "UartLinkStart",
                "process_rx_frames",
                "reset_uart_dma_listener",
                "StartReceive",
            )
        for address, name in functions:
            # The vector table retains weak UART IRQ aliases to the vendor
            # Default_Handler even though no UART peripheral code is linked.
            if address == addresses.get("Default_Handler"):
                continue
            if any(token in name for token in forbidden):
                raise ValueError(f"excluded subsystem in raw DSP: {name}")
        if (
            "wavex_raw_dsp_report" not in addresses
            or "__wrap_HAL_DMA_IRQHandler" not in addresses
        ):
            raise ValueError("raw DSP counters or DMA wrapper missing")
        for name in (
            "wavex_raw_dsp_report",
            "wavex_raw_dsp_dma_errors",
            "wavex_raw_dsp_sai_errors",
        ):
            if not 0x20000000 <= addresses[name] < 0x20010000:
                raise ValueError(f"bench state outside static DTCM: {name}")
    return len(selected)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nm", required=True)
    parser.add_argument("--elf", required=True)
    parser.add_argument("--linker", required=True)
    parser.add_argument("--raw-dsp-bench", action="store_true")
    parser.add_argument("--raw-dsp-addback", type=int, default=0)
    args = parser.parse_args()
    symbols = subprocess.check_output(
        [args.nm, "--defined-only", "-S", args.elf], text=True
    )
    count = check(
        symbols,
        Path(args.linker).read_text(),
        args.raw_dsp_bench,
        args.raw_dsp_addback,
    )
    print(f"Callback SRAM placement verified: {count} unique function bodies")


if __name__ == "__main__":
    main()
