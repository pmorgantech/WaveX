#!/usr/bin/env python3
"""Capture SSL 2+ Mk II physical inputs 1/2 directly through ALSA.

Requires the host arecord utility. The hardware exposes four USB channels;
loopback channels 3/4 are discarded. No software remixing/resampling is used.
"""
import argparse
import array
import json
import math
import subprocess
import sys
import time
import wave
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("output", type=Path, help="WAV output path")
parser.add_argument("--seconds", type=int, required=True)
parser.add_argument("--device", default="hw:CARD=II,DEV=0")
args = parser.parse_args()
if args.seconds <= 0:
    parser.error("--seconds must be positive")
base, seconds = args.output, args.seconds
if base.with_suffix(".wav").exists():
    parser.error("capture already exists")
cmd = [
    "arecord",
    "-D",
    args.device,
    "-t",
    "raw",
    "-f",
    "S32_LE",
    "-r",
    "48000",
    "-c",
    "4",
    "-d",
    str(seconds),
    "--fatal-errors",
    "--buffer-size",
    "48000",
    "--period-size",
    "4800",
]
started = time.time()
with base.with_suffix(".stderr").open("wb") as errors:
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=errors)
    frames = 0
    peak = [0, 0]
    squares = [0, 0]
    clips = [0, 0]
    pending = b""
    with wave.open(str(base.with_suffix(".wav")), "wb") as wav:
        wav.setnchannels(2)
        wav.setsampwidth(4)
        wav.setframerate(48000)
        while True:
            data = proc.stdout.read(76800)
            if not data:
                break
            pending += data
            count = len(pending) // 16 * 16
            values = array.array("i", pending[:count])
            pending = pending[count:]
            if sys.byteorder != "little":
                values.byteswap()
            # Retain physical inputs 1/2; discard USB loopback channels 3/4.
            pairs = zip(values[::4], values[1::4])
            stereo = array.array("i", (v for pair in pairs for v in pair))
            for c in (0, 1):
                samples = stereo[c::2]
                observed_peak = max((abs(x) for x in samples), default=0)
                peak[c] = max(peak[c], observed_peak)
                squares[c] += sum(x * x for x in samples)
                clips[c] += sum(abs(x) >= 2147000000 for x in samples)
            frames += len(stereo) // 2
            if sys.byteorder != "little":
                stereo.byteswap()
            wav.writeframesraw(stereo.tobytes())
    code = proc.wait()
power = [x / max(frames, 1) / 2**62 for x in squares]
result = dict(
    command=cmd,
    started_unix=started,
    ended_unix=time.time(),
    returncode=code,
    frames=frames,
    expected_frames=48000 * seconds,
    retained_hardware_channels=[1, 2],
    peak_dbfs=[20 * math.log10(max(x, 1) / 2147483648) for x in peak],
    rms_dbfs=[10 * math.log10(max(x, 1e-30)) for x in power],
    clips=clips,
    pending_bytes=len(pending),
    stderr=base.with_suffix(".stderr").read_text(),
)
base.with_suffix(".json").write_text(json.dumps(result, indent=2) + "\n")
print(json.dumps(result, indent=2))
if code or frames != 48000 * seconds or pending:
    sys.exit("capture incomplete; inspect the JSON/stderr sidecars")
