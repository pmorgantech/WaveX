"""HV-050 step n: ROM waveforms and the Init sounds (Stage 8b).

The Daisy bakes sine, triangle, saw and square into flash, registers them
as resident Samples at boot and, in an empty session, builds Voices and
Presets 1-4 (Init Saw, Square, Triangle, Sine) with Track 1 bound to
Preset 1. Every test starts from a Daisy reset, the only way to reach the
boot state, and the module leaves the boards in it again.

The reset is the documented bench recipe: stop the loggers, reset through
the ST-Link, start the loggers (all inside the bench container).
"""

import os
import struct
import subprocess
import time
from pathlib import Path

import pytest
from wavex_target import TargetError

CONTAINER = os.environ.get("WAVEX_BENCH_CONTAINER", "wavex-bench")
ROM_TABLES = 34  # sine + 3 waves x 11 octave zones
BOOT_NAMES = ("Init_Saw", "Init_Square", "Init_Triangle", "Init_Sine")


def _bench(*argv, timeout=60):
    command = list(argv)
    if os.environ.get("WAVEX_DEVCONTAINER") != "1":
        command = [
            "docker",
            "exec",
            "-w",
            "/workspaces/WaveX",
            CONTAINER,
            *argv,
        ]
    subprocess.run(
        command,
        cwd=Path(__file__).resolve().parents[2],
        check=False,
        timeout=timeout,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )


def _answers(daisy):
    """probe(), but a port that is still re-enumerating is just 'no'."""
    try:
        return daisy.probe()
    except OSError:
        return False


def _reset_daisy(daisy, esp32, timeout=60.0):
    """Reboots the Daisy and waits for it, and the link, to be back."""
    _bench("make", "logs-stop")
    _bench(
        "timeout",
        "40",
        "openocd",
        "-f",
        "interface/stlink.cfg",
        "-f",
        "target/stm32h7x.cfg",
        "-c",
        "init; reset run; shutdown",
    )
    _bench("make", "logs-start")
    deadline = time.monotonic() + timeout
    while not _answers(daisy):
        if time.monotonic() > deadline:
            raise TargetError("daisy: no answer after the reset")
        time.sleep(0.5)
    esp32.perform()
    # The Project service answers a moment after the Daisy does; the tests
    # that follow start from Project New, which needs it.
    esp32.open_mode("System", "Projects")
    esp32.wait_state(projectready=1, timeout=60)
    esp32.perform()


def _resident(daisy):
    """How many Samples are resident (SAMPLES lists only the first ids)."""
    return int(daisy.cmd("SAMPLES")["n"])


def _track_one(daisy, timeout=30.0):
    """Track 1's binding text once the link has delivered it."""
    deadline = time.monotonic() + timeout
    while True:
        bound = daisy.tracks()[0]
        if bound.startswith("instrument:"):
            return bound
        if time.monotonic() > deadline:
            raise TargetError(f"daisy: Track 1 never bound ({bound})")
        time.sleep(0.5)


def _at_boot_state(daisy):
    """True while the Init sounds still stand as boot left them."""
    try:
        sounds = daisy.cmd("SOUNDS")
        return (
            sounds["voices"] == "4"
            and sounds["presets"] == "4"
            and daisy.tracks()[0] == "instrument:Init_Saw"
            and _resident(daisy) == ROM_TABLES
        )
    except TargetError:
        return False


@pytest.fixture(scope="module")
def _boot_module(esp32, daisy):
    # A reset costs about 9 s: once for the module, once to leave the boot
    # state behind, and in between only after a test disturbed it.
    _reset_daisy(daisy, esp32)
    yield
    _reset_daisy(daisy, esp32)


@pytest.fixture(name="booted")
def booted(esp32, daisy, _boot_module):
    if not _at_boot_state(daisy):
        _reset_daisy(daisy, esp32)
    yield


@pytest.mark.both
def test_boot_defaults_bind_track_one_to_init_saw(esp32, daisy, booted):
    assert _track_one(daisy) == "instrument:Init_Saw"
    for track, state in daisy.tracks().items():
        if track:
            assert state == "empty", f"Track {track + 1}: {state}"
    # The ROM tables are resident Samples, unowned except by the Voices.
    assert _resident(daisy) == ROM_TABLES
    # The ESP32 cursor follows Track 1: P1 and V1.
    esp32.track(0)
    st = esp32.wait_state(cpreset=1, cvoice=1, timeout=20)
    assert st["tname"] == "Init_Saw"
    # Four Voices and four Presets, in slot order.
    esp32.open_mode("Voice", "Voices")
    st = esp32.wait_state(poolready=1, poolcount=4)
    assert st["poolname"] == BOOT_NAMES[0]
    esp32.open_mode("Preset", "Presets")
    st = esp32.wait_state(presetready=1, presetcount=4)
    assert st["presetname"] == BOOT_NAMES[0]
    # The boot sounds are the clean baseline: nothing to save yet.
    esp32.open_mode("System", "Projects")
    st = esp32.wait_state(projectready=1)
    assert st["projectdirty"] == "0"
    esp32.perform()


@pytest.mark.both
def test_track_one_plays_a_note_from_the_init_saw(esp32, daisy, booted):
    _track_one(daisy)
    daisy.wait_state(voices=0, timeout=10)
    for note in (36, 60, 96):  # three octave tables
        daisy.note(0, note)
        daisy.wait_state(voices=lambda v: int(v) > 0)
        daisy.note(0, note, on=False)
        daisy.wait_state(voices=0, timeout=10)
    # An unbound Track stays silent.
    daisy.note(1, 60)
    time.sleep(0.5)
    assert daisy.state()["voices"] == "0"
    daisy.note(1, 60, on=False)


@pytest.mark.both
def test_clear_all_leaves_the_tables_and_new_keeps_the_empty_sounds(
    esp32, daisy, booted
):
    _track_one(daisy)
    assert _resident(daisy) == ROM_TABLES
    daisy.clear_all_sounds(discard=True)
    assert esp32.pools_empty(timeout=10)
    assert all(state == "empty" for state in daisy.tracks().values())
    # Unowned but still resident: Unload stays the user's choice.
    assert _resident(daisy) == ROM_TABLES
    daisy.note(0, 60)
    time.sleep(0.5)
    assert daisy.state()["voices"] == "0"
    daisy.note(0, 60, on=False)
    # Project New clears the sequence and keeps the (now empty) sounds;
    # the boot defaults only ever fill a fresh boot.
    daisy.project_new(discard=True)
    time.sleep(1.5)
    assert esp32.pools_empty(timeout=10)
    assert all(state == "empty" for state in daisy.tracks().values())
    assert _resident(daisy) == ROM_TABLES


MSG_SAMPLE_AUDITION = 0x4B
MSG_SAMPLE_STOP_REQ = 0x33


def _stream(daisy, timeout=5.0, **want):
    deadline = time.monotonic() + timeout
    while True:
        state = daisy.cmd("STREAM")
        if all(
            (
                predicate(state.get(key, ""))
                if callable(predicate)
                else state.get(key) == str(predicate)
            )
            for key, predicate in want.items()
        ):
            return state
        if time.monotonic() >= deadline:
            raise TargetError(f"stream never met {want}; last {state}")
        time.sleep(0.1)


@pytest.mark.both
def test_rom_sample_audition_streams_the_resident_table(esp32, daisy, booted):
    """A `rom:` sample has no card file: audition reads the table in RAM.

    The stream reports the table's own rate (56,320 Hz, which no card WAV
    here has), mono 16-bit, looping the whole 2048-frame cycle, and the card
    is never opened (no 'WAV open failed' line from the Daisy).
    """
    _track_one(daisy)
    ids = daisy.samples()
    assert ids, "the ROM tables are resident after boot"
    sample = ids[0]
    daisy.msg(MSG_SAMPLE_AUDITION, struct.pack("<H", sample))
    state = _stream(daisy, open=1, id=sample, rewinds=lambda n: int(n) >= 3)
    assert state["rate"] == "56320", state
    assert (state["channels"], state["bits"]) == ("1", "16"), state
    assert (state["start"], state["end"]) == ("0", "2048"), state
    assert state["loop"] == "1", state
    assert daisy.state()["underruns"] == "0"
    daisy.msg(MSG_SAMPLE_STOP_REQ, bytes(4))
    _stream(daisy, open=0)


@pytest.mark.both
def test_sample_edit_waveform_preview_draws_a_rom_sample(
    esp32, daisy, booted, tmp_path
):
    """The Sample Edit waveform of a `rom:` sample comes from the resident
    table (the envelope request names the Pool id), not from a card read."""
    from PIL import Image

    _track_one(daisy)
    sample = daisy.samples()[0]
    # Memory view focus -> EDIT makes it the cursor Sample and opens Edit.
    esp32.open_mode("Sample", "Samples")
    esp32.page("VIEW", "Memory")
    esp32.wait_state(samples="Memory", rows=lambda n: int(n) > 0)
    deadline = time.monotonic() + 20
    while int(esp32.state()["focusid"]) != sample:
        assert time.monotonic() < deadline, esp32.state()
        esp32.key("SHIFT")
        esp32.wait_state(shift=1)
        esp32.softkey("Down")
        time.sleep(0.5)
        if esp32.state()["shift"] == "1":
            esp32.key("SHIFT")
    esp32.wait_state(sk1="Edit", sk1en="1", focusid=sample)
    esp32.softkey("Edit")
    esp32.wait_state(mode="Sample", tab="Edit", editid=sample)
    time.sleep(2.5)  # envelope request, reply and a redraw
    shot = tmp_path / "rom_edit.png"
    script = os.path.join(
        os.path.dirname(__file__), "..", "..", "scripts", "esp32_screenshot.py"
    )
    subprocess.run(
        ["python3", script, "--out", str(shot), "--timeout", "20"],
        check=True,
        timeout=40,
    )
    image = Image.open(shot).convert("RGB")
    # The waveform panel is the 1256 x 290 card under the header strip; the
    # trace is the accent colour. A blank preview is a flat panel.
    accent = 0
    for x in range(14, 1264, 2):
        for y in range(84, 366, 2):
            r, g, b = image.getpixel((x, y))
            if b > 200 and g > 150 and r < 120:
                accent += 1
    assert accent > 300, f"no waveform drawn ({accent} accent pixels)"
    esp32.perform()
