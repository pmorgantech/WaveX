"""DP-009 card-backed Kit/Instrument allocation screen; replaces bench session.
Keeps source files untouched and creates no saved files. Run in devcontainer
with managed loggers, on the explicitly recorded image.
"""

import argparse
import hashlib
import json
import struct
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests/hil"))
from test_instrument_file import _op, _outcome, _wait_track  # noqa: E402
from wavex_target import GM_PAD_FIRST_NOTE, Daisy  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--image",
        type=Path,
        required=True,
        help="exact already-flashed Daisy BIN",
    )
    filename = time.strftime("sample-allocation-%Y%m%d-%H%M%S")
    default_output = ROOT / "logs" / filename
    parser.add_argument(
        "--output",
        type=Path,
        default=default_output,
    )
    args = parser.parse_args()
    stem = args.output
    stem.parent.mkdir(parents=True, exist_ok=True)
    result = {
        "samples": [],
        "image_sha256": hashlib.sha256(args.image.read_bytes()).hexdigest(),
    }
    with stem.with_suffix(".log").open("w") as log:
        d = Daisy(log)
        try:
            assert d.probe()
            d.msg(0x50, struct.pack("<BBBBHH", 0, 0, 0, 0, 12000, 0))
            d.msg(0x33, bytes(4))
            for t in range(16):
                d.unbind_track(t)
            d.reset_samples()
            d.wait_state(voices=0, samples=0, streaming=0)
            baseline = d.cmd("SAMPLEMEM")
            result["baseline"] = baseline
            # The same arena owns persistent sequencer storage, not just PCM.
            assert int(baseline["reserved"]) >= int(baseline["requested"])
            paths = [f"/Drums/Kicks/bassdr0{i}.wav" for i in range(1, 8)]
            paths += ["/Drums/Kicks/bdfx10.wav", "/Drums/Kicks/bdfx18.wav"]
            prior = baseline
            ids = []
            for i, path in enumerate(paths):
                before = set(d.samples())
                d.load_sample(9200 + i, path)
                deadline = time.monotonic() + 30
                while not (added := set(d.samples()) - before):
                    assert time.monotonic() < deadline, (path, d.state())
                    time.sleep(0.1)
                sid = added.pop()
                ids.append(sid)
                stats = d.cmd("SAMPLEMEM")
                requested = int(stats["requested"]) - int(prior["requested"])
                reserved = int(stats["reserved"]) - int(prior["reserved"])
                result["samples"].append(
                    {
                        "path": path,
                        "id": sid,
                        "requested": requested,
                        "reserved": reserved,
                        "metadata": d.cmd("SAMPLE", sid),
                    }
                )
                prior = stats
            request = _op(d, 0, 4, "DP009 allocation kit")
            assert _outcome(d, 0, request) == 0
            for pad, sid in enumerate(ids):
                request = 9400 + pad
                d.msg(
                    0x60,
                    struct.pack(
                        "<IBBBB256sBBBhBBBBH5x",
                        request,
                        0,
                        7,
                        0,
                        0,
                        b"",
                        0,
                        0,
                        0,
                        0,
                        0,
                        0,
                        pad,
                        0,
                        sid,
                    ),
                )
                assert _outcome(d, 0, request) == 0
                d.note(0, GM_PAD_FIRST_NOTE + pad)
                d.note(0, GM_PAD_FIRST_NOTE + pad, on=False)
            result["kit"] = d.cmd("SAMPLEMEM")
            assert result["kit"] == prior
            d.unbind_track(0)
            d.reset_samples()
            result["kit_reclaimed"] = d.cmd("SAMPLEMEM")
            for key in ("requested", "reserved", "largest"):
                assert result["kit_reclaimed"][key] == baseline[key]
            path = "/99 - Vintage Sound Library/Minimoog/Saw_Synth_Bass.sfz"
            _op(d, 0, 2, path)
            state = _wait_track(d, 0, timeout=60)
            assert state.startswith("instrument:"), state
            result["instrument"] = {
                "path": path,
                "binding": state,
                "stats": d.cmd("SAMPLEMEM"),
            }
            assert int(result["instrument"]["stats"]["objects"]) > 0
            d.note(0, 60)
            d.wait_state(voices=lambda v: int(v) > 0)
            d.note(0, 60, on=False)
            d.unbind_track(0)
            d.reset_samples()
            result["reclaimed"] = d.cmd("SAMPLEMEM")
            for key in (
                "requested",
                "reserved",
                "objects",
                "le1k",
                "le4k",
                "le16k",
                "le64k",
                "gt64k",
            ):
                actual = result["reclaimed"][key]
                assert actual == baseline[key], result["reclaimed"]
            assert result["reclaimed"]["largest"] == baseline["largest"]
            result["state"] = d.state()
            result["heap_stack"] = d.cmd("MEMSTATS")
            result["passed"] = True
        finally:
            encoded = json.dumps(result, indent=2) + "\n"
            stem.with_suffix(".json").write_text(encoded)
            d.close()
    print(json.dumps(result), flush=True)


if __name__ == "__main__":
    main()
