"""Scene ownership and quantized recall through the real UI/UART.

Scenes are Mixer snapshots on Play -> Mixer's Scenes view (keys: Mixer,
Recall, Store; the encoders choose the slot; Shift row: Clear...). Replaces
the unsaved bench Project; does not write or overwrite card files.
Listening, physical controls, power recovery and the full capacity gate are
separate acceptance checks in HV-040.
"""

import struct
import time

import pytest
from test_project_files import _track
from test_project_files import empty_project as project_fixture  # noqa: F401
from test_stereo_channels import _project_mix


def _scenes(esp, slot=1):
    """Play > Mixer with Scene `slot` chosen; returns its STATE."""
    esp.perform()
    esp.wait_state(mode="Play", tab="Perform", shift=0)
    esp.open_mode("Play", "Mixer")
    esp.page("SCENES")
    esp.page("SCENE", slot)
    return esp.wait_state(sceneready=1, scene=slot)


def _mixer(esp, track=1):
    """Play > Mixer on Track `track` (the Project mixer controls)."""
    esp.open_mode("Play", "Mixer")
    esp.page("MIXER")
    esp.page("SELECT", track)
    esp.wait_state(mixready=1, mixtrack=track)


def _used(slot, want=True):
    """sceneused is a bitmask of the occupied Scene slots (bit 0 = slot 1)."""
    bit = 1 << (slot - 1)
    return lambda have: bool(int(have) & bit) == want


def _wait_key(esp, label, timeout=5.0):
    """Waits for the softkey row to show `label` (rows rebuild late)."""
    deadline = time.monotonic() + timeout
    while label not in esp.softkeys():
        assert time.monotonic() < deadline, (label, esp.softkeys())
        time.sleep(0.1)


def _confirm(esp, label):
    """Taps `label` on the normal row (Store, or a prompt's Confirm)."""
    _wait_key(esp, label)
    esp.softkey(label)
    time.sleep(0.4)


def _shifted(esp, label):
    """Taps `label` on the Shift row, leaving Shift off afterwards.

    A tap on the Shift row drops Shift by itself; the armed Clear then asks to
    confirm on the normal row ("Confirm clear"), see _confirm().
    """
    if esp.state()["shift"] != "1":
        esp.key("SHIFT")
        esp.wait_state(shift=1)
    _wait_key(esp, label)
    esp.softkey(label)
    time.sleep(0.4)
    if esp.state()["shift"] == "1":
        esp.key("SHIFT")
    esp.wait_state(shift=0)


def _transport(daisy, command, tempo=12000):
    daisy.msg(0x50, struct.pack("<BBBBHH", command, 0, 0, 0, tempo, 0))


@pytest.mark.both
def test_recall_restores_mix_and_stop_cancels(esp32, daisy, empty_project):
    esp = esp32
    _mixer(esp)
    _project_mix(esp, "LEVEL", 5400)
    _project_mix(esp, "PAN", 16384)
    _project_mix(esp, "MUTE", 1)
    occupied = _used(1)(_scenes(esp)["sceneused"])
    esp.page("SCENESTORE")
    if occupied:  # an occupied slot needs a second press, as on the panel
        esp.wait_state(sceneready=1, sceneerror=0)
        esp.page("SCENESTORE")
    esp.wait_state(sceneready=1, sceneused=_used(1), sceneerror=0)
    _mixer(esp)
    _project_mix(esp, "LEVEL", 6000)
    _project_mix(esp, "PAN", 32768)
    _project_mix(esp, "MUTE", 0)
    _scenes(esp)
    esp.page("SCENERECALL")
    esp.wait_state(sceneready=1, sceneactive=0, sceneerror=0)
    _track(esp, 1, mixgain=5400, mixpan=16384, mixmute=1)
    _mixer(esp)
    _project_mix(esp, "LEVEL", 5900)
    _scenes(esp)
    esp.wait_state(sceneactive=255)
    _transport(daisy, 1, 3000)
    esp.page("SCENERECALL")
    esp.wait_state(scenebusy=1, scenequeued=0)
    _transport(daisy, 0, 3000)
    esp.wait_state(sceneready=1, scenequeued=255, sceneerror=6)
    _track(esp, 1, mixgain=5900)
    _scenes(esp)
    _transport(daisy, 1)
    esp.page("SCENERECALL")
    esp.wait_state(scenebusy=1, scenequeued=0)
    esp.wait_state(sceneready=1, sceneactive=0, sceneerror=0, timeout=5)
    _transport(daisy, 0)
    _track(esp, 1, mixgain=5400, mixpan=16384, mixmute=1)


@pytest.mark.both
def test_store_and_clear_ask_before_replacing_a_scene(
    esp32,
    daisy,
    empty_project,
):
    esp = esp32
    if _used(2)(_scenes(esp, 2)["sceneused"]):  # left over from an earlier run
        _shifted(esp, "Clear...")
        _confirm(esp, "Confirm clear")
        esp.wait_state(sceneready=1, sceneused=_used(2, False), sceneerror=0)
    _confirm(esp, "Store")
    esp.wait_state(sceneready=1, sceneused=_used(2), sceneerror=0)
    # An occupied slot needs a second press: a prompt (Cancel / Confirm).
    _confirm(esp, "Store")
    _confirm(esp, "Confirm store")
    esp.wait_state(sceneready=1, sceneused=_used(2), sceneerror=0)
    _shifted(esp, "Clear...")
    _confirm(esp, "Confirm clear")
    esp.wait_state(sceneready=1, sceneused=_used(2, False), sceneerror=0)
    esp.perform()
