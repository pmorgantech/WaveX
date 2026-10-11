"""New matrix destinations use the common live Instrument undo/save path."""

import time

import pytest
from test_oscillators import _instrument, _wait_new, _wait_osc
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


@pytest.mark.parametrize("destination", [5, 6])
@pytest.mark.both
@pytest.mark.sdcard
def test_matrix_destination_preview_undo_and_wxi(
    esp32, daisy, sequence_samples, destination
):
    esp = esp32
    # The Daisy drops a request id it has finished: one id set per case.
    ids = [899000 + destination * 10 + n for n in range(4)]
    _instrument(daisy, ids[1], 9, "HIL destination matrix")
    _wait_new(daisy, 0, "HIL destination matrix")
    daisy.bind_track(0, sequence_samples[0])
    _wait_osc(daisy, 0, busy=0, valid=1, zones=1)
    esp.perform()
    esp.track(0)
    esp.open_mode("Voice", "Mod")
    esp.wait_state(tab="Mod", modready=1, modvalid=1)
    esp.page_retry("SLOT", 8)
    daisy.note(0, 60, 127)
    daisy.wait_state(voices=1)
    esp.page("SOURCE", 1)
    esp.page("DEST", destination)
    esp.page("DEPTH", 16384)
    esp.wait_state(editdirty=1, editpending=0, moddirty=0)
    route = daisy.cmd("MOD", 0, 7)
    assert route["destination"] == str(destination)
    assert route["depth"] == "16384"
    esp.softkey("Apply")
    esp.wait_state(editdirty=0, editpending=0)
    esp.page("DEPTH", -16384)
    esp.wait_state(editdirty=1, editpending=0, moddirty=0)
    assert daisy.cmd("MOD", 0, 7)["depth"] == "-16384"
    esp.softkey("Revert")
    esp.wait_state(editdirty=0, editpending=0, moddepth=16384)
    esp.softkey("Clear")
    esp.wait_state(editdirty=1, editpending=0, moddepth=0)
    assert daisy.cmd("MOD", 0, 7)["destination"] == "0"
    esp.softkey("Revert")
    esp.wait_state(editdirty=0, editpending=0, moddepth=16384)
    daisy.wait_state(voices=1)
    name = "HIL route " + str(destination) + " " + str(int(time.time()))
    _instrument(daisy, ids[2], 5, name)
    _wait_osc(daisy, 0, completed=ids[2], busy=0, error=0)
    esp.perform()
    daisy.bind_track(0, 0)
    _instrument(daisy, ids[3], 2, "0:/wavex/voices/" + name + ".wxv")
    _wait_osc(daisy, 0, busy=0, valid=1, zones=1)
    route = daisy.cmd("MOD", 0, 7)
    assert route["destination"] == str(destination)
    assert route["depth"] == "16384"
