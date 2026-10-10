"""Scene ownership and quantized recall through the real UI/UART.

Scenes are Mixer snapshots on Play -> Mixer (Shift row: Store, Recall,
Slot -, Slot +, Clear). Replaces the unsaved bench Project; does not write
or overwrite card files.
Listening, physical controls, power recovery and the full capacity gate are
separate acceptance checks in HV-040.
"""

import struct

import pytest
from test_project_files import _track
from test_project_files import empty_project as project_fixture  # noqa: F401
from test_stereo_channels import _project_mix


def _scenes(esp, slot=1):
    """Play > Mixer with Scene `slot` chosen; returns its STATE."""
    esp.perform()
    esp.wait_state(mode="Play", tab="Perform", shift=0)
    esp.open_mode("Play", "Mixer")
    esp.page("SCENE", slot)
    return esp.wait_state(sceneready=1, scene=slot)


def _shifted(esp, label):
    """Taps `label` on the Shift row, then leaves Shift off."""
    if esp.state()["shift"] != "1":
        esp.key("SHIFT")
        esp.wait_state(shift=1)
    esp.softkey(label)
    esp.key("SHIFT")
    esp.wait_state(shift=0)


def _transport(daisy, command, tempo=12000):
    daisy.msg(0x50, struct.pack("<BBBBHH", command, 0, 0, 0, tempo, 0))


@pytest.mark.both
def test_recall_restores_mix_and_stop_cancels(esp32, daisy, empty_project):
    esp = esp32
    _track(esp, 1)
    _project_mix(esp, "LEVEL", 5400)
    _project_mix(esp, "PAN", 16384)
    _project_mix(esp, "MUTE", 1)
    _scenes(esp)
    esp.page("SCENESTORE")
    esp.wait_state(sceneready=1, sceneused=1, sceneerror=0)
    _track(esp, 1)
    _project_mix(esp, "LEVEL", 6000)
    _project_mix(esp, "PAN", 32768)
    _project_mix(esp, "MUTE", 0)
    _scenes(esp)
    esp.page("SCENERECALL")
    esp.wait_state(sceneready=1, sceneactive=0, sceneerror=0)
    _track(esp, 1, mixgain=5400, mixpan=16384, mixmute=1)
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
    _scenes(esp, 2)
    _shifted(esp, "Store")
    esp.wait_state(sceneready=1, sceneused=1, sceneerror=0)
    # An occupied slot needs a second press, as on the panel.
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Store")
    assert "Confirm store" in esp.softkeys()
    esp.softkey("Confirm store")
    esp.wait_state(sceneready=1, sceneused=1, sceneerror=0)
    esp.softkey("Clear")
    assert "Confirm clear" in esp.softkeys()
    esp.softkey("Confirm clear")
    esp.wait_state(sceneready=1, sceneused=0, sceneerror=0)
    esp.key("SHIFT")
    esp.wait_state(shift=0)
    esp.perform()
