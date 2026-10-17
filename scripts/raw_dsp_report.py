"""GDB command: raw-dsp-report <output.json>, after automatic capture freeze.

Source this file in GDB with the tested ELF loaded. Attach only AFTER the
configured capture duration plus a margin: halting a running capture perturbs
audio DMA and invalidates that run. No serial/USB reporting runs on the target.
"""

import hashlib
import json
from pathlib import Path

STAGES = (
    "oscillators",
    "modulation_envelopes",
    "filters",
    "mixing",
    "output_gain",
)
BIN_CYCLES = 512
BINS = 1024


def summarize(values, histogram, budget, core_hz):
    """Validate a completed accumulator and return bounded quantiles."""
    calls = values["calls"]
    if not calls or sum(histogram) != calls or len(histogram) != BINS:
        raise ValueError("empty or inconsistent callback histogram")
    if budget <= 0 or core_hz <= 0:
        raise ValueError("invalid running clock/budget")
    rank = calls - calls // 100
    cumulative = 0
    p99 = values["max"]
    for index, count in enumerate(histogram):
        cumulative += count
        if cumulative >= rank:
            if index < BINS - 1:
                p99 = min(values["max"], (index + 1) * BIN_CYCLES)
            break
    return {
        **values,
        "average_cycles": values["total"] / calls,
        "average_cpu_percent": 100 * values["total"] / calls / budget,
        "p99_upper_cycles": p99,
        "p99_bin_cycles": BIN_CYCLES,
        "histogram_overflow_calls": histogram[-1],
        "maximum_cpu_percent": 100 * values["max"] / budget,
        "maximum_microseconds": 1_000_000 * values["max"] / core_hz,
    }


def register_gdb_command():
    import gdb

    class RawDspReport(gdb.Command):
        def __init__(self):
            super().__init__("raw-dsp-report", gdb.COMMAND_USER)

        def invoke(self, arg, from_tty):
            del from_tty
            args = gdb.string_to_argv(arg)
            if len(args) != 1:
                raise gdb.GdbError("usage: raw-dsp-report <output.json>")
            report = gdb.parse_and_eval("wavex_raw_dsp_report")
            report.fetch_lazy()  # one complete halted DTCM snapshot

            def number(name):
                return int(report[name])

            if number("version") not in (1, 2, 3) or number("ready") != 1:
                raise gdb.GdbError("bad report version or audio startup")
            if not number("frozen"):
                raise gdb.GdbError(
                    "capture has not frozen; this halt invalidated it. "
                    "Reset, run without a debugger, then attach after capture."
                )
            data = {
                name: number(name)
                for name in (
                    "version",
                    "core_hz",
                    "sample_rate",
                    "block_size",
                    "budget",
                    "scenario",
                    "topology",
                    "detail",
                    "voices",
                    "oscillators",
                    "capture_frames",
                    "rendered_frames",
                    "accounting_max",
                    "service_with_accounting_max",
                    "callback_shape_errors",
                )
            }
            data["scenario"] = "ABCDE"[data["scenario"] - 1]
            data["output_probe"] = (
                number("output_probe") if number("version") >= 2 else 0
            )
            data["topology"] = ("SVF", "LADDER")[data["topology"]]
            data["control_hz"] = (
                number("control_hz") if number("version") >= 3 else 1000
            )
            if number("version") >= 3:
                data["control_ticks"] = number("control_ticks")
                data["envelope_retriggers"] = number("envelope_retriggers")
            data["measured_audio_seconds"] = (
                data["rendered_frames"] / data["sample_rate"]
            )
            for name in ("callback", "dma_service"):
                value = report[name]
                counters = {
                    key: int(value[key])
                    for key in ("calls", "total", "overruns", "last", "max")
                }
                histogram = [
                    int(value["histogram"]["_M_elems"][i]) for i in range(BINS)
                ]
                data[name] = summarize(
                    counters, histogram, data["budget"], data["core_hz"]
                )
                data[name]["histogram"] = histogram
            if (
                data["rendered_frames"] < data["capture_frames"]
                or data["callback"]["calls"] != data["dma_service"]["calls"]
                or data["rendered_frames"]
                != data["callback"]["calls"] * data["block_size"]
                or data["callback_shape_errors"]
            ):
                raise gdb.GdbError(
                    "inconsistent capture duration/callback shape; reject run"
                )
            data["dma_underruns"] = None
            data["dma_transfer_errors"] = int(
                gdb.parse_and_eval("wavex_raw_dsp_dma_errors")
            )
            data["sai_error_callbacks"] = int(
                gdb.parse_and_eval("wavex_raw_dsp_sai_errors")
            )
            data["output_conversion_and_return"] = {
                key: int(report["output_conversion"][key])
                for key in ("total", "last", "max")
            }
            data["stages"] = None
            if data["detail"]:
                data["stages"] = {
                    name: {
                        **{
                            key: int(report["stages"]["_M_elems"][i][key])
                            for key in ("total", "last", "max")
                        },
                        "at_dma_service_peak": int(
                            report["peak_stages"]["_M_elems"][i]
                        ),
                    }
                    for i, name in enumerate(STAGES)
                }
            data["addback"] = None
            if gdb.lookup_global_symbol("wavex_raw_addback_report"):
                extra = gdb.parse_and_eval("wavex_raw_addback_report")
                extra.fetch_lazy()
                data["addback"] = {}
                for field in extra.type.fields():
                    data["addback"][field.name] = int(extra[field.name])
                finished = data["addback"]["finished"]
                ready = data["addback"]["ready"]
                if not finished or not ready:
                    message = "add-back snapshot incomplete; reject run"
                    raise gdb.GdbError(message)
            elf = Path(gdb.current_progspace().filename)
            data["elf"] = str(elf)
            data["elf_sha256"] = hashlib.sha256(elf.read_bytes()).hexdigest()
            binary = elf.with_suffix(".bin")
            if binary.exists():
                digest = hashlib.sha256(binary.read_bytes()).hexdigest()
                data["bin_sha256"] = digest
            data["limitations"] = [
                "DMA stale/replayed halves need physical output capture",
                "DMA service excludes IRQ entry latency and outer entry/exit",
                "service_with_accounting_max excludes final counter stores",
                "detail changes timing; use detail=0 for primary comparisons",
                "fixed notes/retriggers; no admission or voice stealing",
            ]
            if data["output_probe"]:
                data["limitations"].append(
                    "continuity diagnostic replaces left mix; "
                    "timing includes probe work"
                )
            destination = Path(args[0])
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_text(json.dumps(data, indent=2) + "\n")
            gdb.write(
                f"raw DSP: case={data['scenario']} filter={data['topology']} "
                f"block={data['block_size']} detail={data['detail']} "
                f"control_hz={data['control_hz']} "
                f"output_probe={data['output_probe']}\n"
            )
            for name in ("callback", "dma_service"):
                stats = data[name]
                gdb.write(
                    f"{name}: calls={stats['calls']} "
                    f"avg={stats['average_cycles']:.1f} "
                    f"p99<={stats['p99_upper_cycles']} "
                    f"max={stats['max']} cycles "
                    f"max_cpu={stats['maximum_cpu_percent']:.4f}% "
                    f"overruns={stats['overruns']}\n"
                )
            gdb.write(f"DMA underruns unavailable; saved {destination}\n")

    RawDspReport()


if __name__ == "__main__":
    register_gdb_command()
