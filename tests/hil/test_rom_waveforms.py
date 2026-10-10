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
import subprocess
import time

import pytest
from wavex_target import TargetError

CONTAINER = os.environ.get("WAVEX_BENCH_CONTAINER", "wavex-bench")
ROM_TABLES = 34  # sine + 3 waves x 11 octave zones
BOOT_NAMES = ("Init_Saw", "Init_Square", "Init_Triangle", "Init_Sine")


def _bench(*argv, timeout=60):
    subprocess.run(
        ["docker", "exec", "-w", "/workspaces/WaveX", CONTAINER, *argv],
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


@pytest.fixture(name="booted")
def booted(esp32, daisy):
    _reset_daisy(daisy, esp32)
    yield
    _reset_daisy(daisy, esp32)  # leave the boot state behind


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
