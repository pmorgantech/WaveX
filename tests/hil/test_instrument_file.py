"""The Instrument file on hardware (track-and-patch-model.md §3.3).

An import saves as `.wxi` and loads back onto another Track; "Save with
samples" makes a folder that loads on its own; a new Instrument can be saved
before it has a zone; a name that is taken, or a Track with nothing on it, is
refused. Backend-only by design, like test_track_routing.py: every operation
is the `MSG_INST_OP` the frontend would send, written to the Daisy console,
and every outcome is read from OSC, TRACKS, SAMPLES and the WXI_SAVE line.

Needs the `--hil-sfz` set on the card (default the Minimoog Saw_Synth_Bass,
2.7 MB across seven WAVs). Writes under /wavex/instruments/ with a
timestamped name, and leaves what it wrote there; the Tracks it fills are
emptied afterwards.
"""

import re
import struct
import time

import pytest

MSG_INST_OP = 0x60
INST_OP_SFZ_LOAD = 2
INST_OP_NEW = 4
INST_OP_SAVE = 5
INST_OP_SET_NAME = 6
INST_OP_FLAG_WITH_SAMPLES = 0x01
INST_ERROR_BAD_FILE = 1
INST_ERROR_EXISTS = 9

_SAVED = r"WXI_SAVE: wrote '([^']*)' from Track (\d+) \((\d+) samples copied\)"
_request = int(time.time()) % 100000 * 10


def _op(daisy, track, op, text="", flags=0):
    """Sends one MSG_INST_OP; returns its request id."""
    global _request
    _request += 1
    daisy.msg(
        MSG_INST_OP,
        struct.pack(
            "<IBBBB256sBBBhBBBBH5x",
            _request,
            track,
            op,
            flags,
            0,
            text.encode(),
            *([0] * 9),
        ),
    )
    return _request


def _outcome(daisy, track, request, timeout=60.0):
    """The error a save, name or new request finished with (OSC's
    completed/error pair, which every Instrument edit reports through)."""
    deadline = time.monotonic() + timeout
    while True:
        state = daisy.cmd("OSC", track, 0)
        if state.get("completed") == str(request) and state["busy"] == "0":
            return int(state["error"])
        assert time.monotonic() < deadline, state
        time.sleep(0.1)


def _save(daisy, track, name, with_samples):
    """Saves and returns (path, samples copied) from the Daisy's log line.
    The line is awaited before anything else is sent: a console command
    reads the log too, and would consume it."""
    flags = INST_OP_FLAG_WITH_SAMPLES if with_samples else 0
    request = _op(daisy, track, INST_OP_SAVE, name, flags)
    line = daisy.expect_log(_SAVED, timeout=60.0)
    path, saved_from, copied = re.search(_SAVED, line).groups()
    assert int(saved_from) == track, line
    assert _outcome(daisy, track, request) == 0
    return path, int(copied)


def _wait_track(daisy, track, timeout=30.0):
    deadline = time.monotonic() + timeout
    while True:
        state = daisy.tracks()[track]  # "loading:<name>" while it reads
        if not state.startswith("loading"):
            return state
        assert time.monotonic() < deadline, state
        time.sleep(0.2)


def _plays(daisy, track):
    daisy.wait_state(voices="0", timeout=5.0)
    daisy.note(track, 60, 100)
    time.sleep(0.35)
    voices = int(daisy.state()["voices"])
    daisy.note(track, 60, 0, on=False)
    daisy.wait_state(voices="0", timeout=5.0)
    return voices > 0


@pytest.fixture
def claim(daisy):
    """Hands out empty Tracks and empties them again afterwards."""
    claimed = []

    def take():
        for track, state in sorted(daisy.tracks().items()):
            if state == "empty" and track not in claimed:
                claimed.append(track)
                return track
        pytest.skip("no empty Track on the Daisy")

    yield take
    for track in claimed:
        daisy.bind_track(track, 0)
    daisy.reset_samples()


@pytest.fixture
def imported(daisy, claim, sfz_path):
    """A Track holding the .sfz import; yields (track, its samples)."""
    track = claim()
    before = set(daisy.samples())
    _op(daisy, track, INST_OP_SFZ_LOAD, sfz_path)
    state = _wait_track(daisy, track)
    assert state.startswith("instrument:"), state
    samples = set(daisy.samples()) - before
    assert samples, "the import made nothing resident"
    return track, samples


def _name(tag):
    return f"HIL {tag} {int(time.time()) % 1000000}"


@pytest.mark.daisy
@pytest.mark.sdcard
def test_a_plain_save_references_the_library_in_place(
    daisy,
    claim,
    imported,
):
    track, _ = imported
    name = _name("plain")
    path, copied = _save(daisy, track, name, with_samples=False)
    assert path == f"0:/wavex/instruments/{name}.wxi"
    assert copied == 0

    # The .wxi names the card files the import did, so loading it is all
    # Pool hits: nothing new becomes resident.
    before = set(daisy.samples())
    other = claim()
    _op(daisy, other, INST_OP_SFZ_LOAD, path)
    assert _wait_track(daisy, other).startswith("instrument:")
    assert set(daisy.samples()) == before
    assert _plays(daisy, other)


@pytest.mark.daisy
@pytest.mark.sdcard
def test_save_with_samples_makes_a_folder_that_loads_on_its_own(
    daisy,
    claim,
    imported,
):
    track, samples = imported
    name = _name("copy")
    path, copied = _save(daisy, track, name, with_samples=True)
    assert path == f"0:/wavex/instruments/{name}.wxi"
    assert copied == len(samples)

    # The copy's zones name /wavex/instruments/<name>/, not the originals,
    # so the load cannot reuse a single resident sample: each one comes
    # from the folder, and a load that plays is the folder proven complete.
    before = set(daisy.samples())
    other = claim()
    _op(daisy, other, INST_OP_SFZ_LOAD, path)
    assert _wait_track(daisy, other).startswith("instrument:")
    assert len(set(daisy.samples()) - before) == len(samples)
    assert _plays(daisy, other)

    # Saves only ever write a new copy.
    request = _op(
        daisy,
        track,
        INST_OP_SAVE,
        name,
        INST_OP_FLAG_WITH_SAMPLES,
    )
    assert _outcome(daisy, track, request) == INST_ERROR_EXISTS


@pytest.mark.daisy
@pytest.mark.sdcard
def test_a_new_instrument_is_named_and_saved_before_it_has_a_zone(
    daisy,
    claim,
):
    track = claim()
    request = _op(daisy, track, INST_OP_NEW, "HIL Kit")
    assert _outcome(daisy, track, request) == 0
    name = _name("kit")
    request = _op(daisy, track, INST_OP_SET_NAME, name)
    assert _outcome(daisy, track, request) == 0

    path, copied = _save(daisy, track, name, with_samples=True)
    assert (path, copied) == (f"0:/wavex/instruments/{name}.wxi", 0)

    # A .wxi keeps the name it was saved with. TRACKS shows its first 12
    # characters, spaces flattened to '_' so the reply still splits on them.
    other = claim()
    _op(daisy, other, INST_OP_SFZ_LOAD, path)
    expected = "instrument:" + name[:12].replace(" ", "_")
    assert _wait_track(daisy, other) == expected


@pytest.mark.daisy
def test_saving_an_empty_track_is_refused(daisy, claim):
    track = claim()
    request = _op(daisy, track, INST_OP_SAVE, _name("empty"))
    assert _outcome(daisy, track, request, timeout=5.0) == INST_ERROR_BAD_FILE
    assert daisy.tracks()[track] == "empty"
