#!/usr/bin/env python3
"""Check the diagnostic output probe against an independent PCM32 capture.

Requires NumPy and SciPy in a host analysis environment, not on the device.
Detected discontinuities do not determine capacity acceptance.
"""

import argparse
import json
import wave
from pathlib import Path

import numpy as np
from scipy.signal import correlate

RATE = 48000
SEED = 0x6D2B79F5


def reference(frames):
    def symbols():
        state = SEED
        while True:
            state ^= (state << 13) & 0xFFFFFFFF
            state ^= state >> 17
            state ^= (state << 5) & 0xFFFFFFFF
            yield (state >> 16) - 32768

    count = (frames + 3) // 4
    values = np.fromiter(symbols(), dtype=np.float32, count=count)
    return np.repeat(values * np.float32(0.05 / 32768), 4)[:frames]


def match(source, observed, begin, end):
    begin = max(0, int(begin))
    end = min(len(source) - len(observed) + 1, int(end))
    if end <= begin:
        raise ValueError("reference does not cover capture/search window")
    stop = end + len(observed) - 1
    x = np.asarray(source[begin:stop], dtype=float)
    y = np.asarray(observed, dtype=float)
    y = y - y.mean()
    n = len(y)
    sums = np.r_[0.0, np.cumsum(x)]
    sums2 = np.r_[0.0, np.cumsum(x * x)]
    energy = sums2[n:] - sums2[:-n]
    energy -= (sums[n:] - sums[:-n]) ** 2 / n
    scores = np.abs(correlate(x, y, mode="valid", method="auto"))
    scores /= np.sqrt(np.maximum(energy * np.dot(y, y), 1e-30))
    index = int(np.argmax(scores))
    fraction = 0.0
    if 0 < index < len(scores) - 1:
        a, b, c = scores.take([index - 1, index, index + 1])
        denominator = a - 2 * b + c
        if denominator < -1e-12:
            fraction = float(np.clip(0.5 * (a - c) / denominator, -0.5, 0.5))
    return begin + index + fraction, float(scores[index])


def analyze(source, observed, min_correlation=0.82):
    observed = np.asarray(observed, dtype=float)
    if len(observed) < RATE:
        raise ValueError("capture must contain at least one second")
    if not np.isfinite(observed).all():
        raise ValueError("capture contains non-finite samples")
    if np.max(np.abs(observed)) >= 0.999:
        raise ValueError("capture clips; lower gain before testing")
    # A long anchor identifies this non-repeating sequence, including polarity.
    anchor_frame, width = 4800, 2048
    anchor_end = anchor_frame + width
    anchor, quality = match(
        source,
        observed[anchor_frame:anchor_end],
        0,
        len(source) - width,
    )
    if quality < 0.65:
        raise ValueError(f"probe not identified: correlation {quality:.3f}")
    offset = anchor - anchor_frame
    coarse = []
    for frame in range(4800, len(observed) - width, 4800):
        predicted = frame + offset
        segment = observed[slice(frame, frame + width)]
        lower, upper = predicted - 96, predicted + 97
        location, score = match(source, segment, lower, upper)
        coarse.append((frame, location - frame, score))
        offset = location - frame
    coarse = np.asarray(coarse)
    good = coarse[:, 2] >= 0.65
    if np.count_nonzero(good) < 4:
        raise ValueError("too few matched windows for clock drift")
    points = coarse[good]
    slopes = np.diff(points[:, 1]) / np.diff(points[:, 0])
    drift = float(np.median(slopes))
    offset = float(np.median(points[:, 1] - drift * points[:, 0]))
    for _ in range(3):
        residual = points[:, 1] - offset - drift * points[:, 0]
        keep = np.abs(residual) < 2
        if np.count_nonzero(keep) < 4:
            break
        drift, offset = np.polyfit(points[keep, 0], points[keep, 1], 1)
    coarse_residual = coarse[:, 1] - offset - drift * coarse[:, 0]
    events = []
    scores = []
    # 2-ms windows every 0.5 ms; 100-ms edges are explicitly excluded.
    fine_frames = range(4800, len(observed) - 4800 - 96 + 1, 24)
    for frame in fine_frames:
        predicted = frame * (1 + drift) + offset
        segment = observed[slice(frame, frame + 96)]
        location, score = match(source, segment, predicted - 4, predicted + 5)
        scores.append(score)
        if score < min_correlation or abs(location - predicted) > 2.5:
            if events and frame <= events[-1][1] + 96:
                events[-1][1] = frame + 96
                events[-1][2] = min(events[-1][2], score)
            else:
                events.append([frame, frame + 96, score])
    phase_errors = np.abs(coarse_residual)
    worst_frame = fine_frames[int(np.argmin(scores))]
    return {
        "frames": len(observed),
        "rate": RATE,
        "anchor_correlation": quality,
        "clock_drift_ppm": float(drift * 1e6),
        "reference_offset_frames": float(offset),
        "coarse_max_phase_error_frames": float(np.max(phase_errors)),
        "coarse_bad_windows": int(np.count_nonzero(phase_errors > 2.5)),
        "fine_windows": len(scores),
        "fine_min_correlation": float(min(scores)),
        "worst_window_start_s": worst_frame / RATE,
        "worst_window_end_s": (worst_frame + 96) / RATE,
        "correlation_threshold": min_correlation,
        "excluded_start_frames": fine_frames[0],
        "excluded_end_frames": len(observed) - (fine_frames[-1] + 96),
        "suspect_events": [
            {"start_s": a / RATE, "end_s": b / RATE, "min_correlation": c}
            for a, b, c in events
        ],
        "capacity_acceptance": False,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--reference-seconds", type=int, required=True)
    parser.add_argument("--channel", type=int, choices=(1, 2), default=1)
    parser.add_argument("--min-correlation", type=float, default=0.82)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.reference_seconds <= 0 or not 0 < args.min_correlation < 1:
        parser.error("invalid reference duration or correlation threshold")
    with wave.open(str(args.capture), "rb") as wav:
        fmt = (wav.getframerate(), wav.getsampwidth(), wav.getnchannels())
        if fmt != (RATE, 4, 2):
            parser.error("capture must be stereo PCM32 at 48 kHz")
        samples = np.frombuffer(wav.readframes(wav.getnframes()), dtype="<i4")
    selected = samples.reshape(-1, 2)[:, args.channel - 1]
    observed = selected.astype(float) / 2**31
    expected = reference(args.reference_seconds * RATE)
    result = analyze(expected, observed, args.min_correlation)
    result.update(capture=str(args.capture), channel=args.channel)
    args.output.write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result, indent=2))
    return int(bool(result["suspect_events"] or result["coarse_bad_windows"]))


if __name__ == "__main__":
    raise SystemExit(main())
