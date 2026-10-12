"""Filter mode preview reaches held DSP and survives WXI save/recall."""

import struct
import time

import pytest
from test_instrument_live import _peak
from test_oscillators import _instrument, _wait_new, _wait_osc
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


@pytest.mark.both
@pytest.mark.sdcard
def test_filter_modes_preview_revert_apply_and_save(
    esp32, daisy, sequence_samples
):  # noqa: E501
    esp = esp32
    _instrument(daisy, daisy.next_request(), 9, "HIL filter modes")
    _wait_new(daisy, 0, "HIL filter modes")
    daisy.bind_track(0, sequence_samples[0])
    _wait_osc(daisy, 0, busy=0, valid=1, zones=1)
    before = daisy.cmd("EDIT", 0)
    # A cutoff above Nyquist gives exact pass/silence assertions on the
    # existing DSP meters when changing the mode of the playing note.
    slot, voice_id = daisy.voice_address(0)
    daisy.msg(
        0x80,
        struct.pack(
            "<IIIBBBBffffBBBBf",
            daisy.next_request(),
            int(before["revision"]),
            voice_id,
            slot,
            3,
            0,
            0,
            96000.0,
            0.0,
            1.0,
            0.5,
            0,
            0,
            0,
            0,
            0.0,
        ),
    )
    assert daisy.cmd("EDIT", 0)["cutoff"] == "96000"
    esp.perform()
    esp.track(0)
    esp.open_mode("Voice", "Filter")
    esp.wait_state(editready=1, filtermode=0)
    esp.key("SHIFT")
    esp.softkey("Apply")
    esp.wait_state(editdirty=0, editpending=0)
    daisy.note(0, 60, 127)
    daisy.wait_state(voices=1)
    assert min(_peak(daisy)) > 100
    esp.page("TYPE", 1)
    esp.wait_state(filtermode=1, editdirty=1, editpending=0)
    assert daisy.cmd("EDIT", 0)["mode"] == "1"
    assert _peak(daisy) == [0, 0]
    esp.key("SHIFT")
    esp.softkey("Revert")
    esp.wait_state(filtermode=0, editdirty=0, editpending=0)
    assert min(_peak(daisy)) > 100
    esp.page("TYPE", 2)
    esp.wait_state(filtermode=2, editdirty=1, editpending=0)
    assert _peak(daisy) == [0, 0]
    esp.key("SHIFT")
    esp.softkey("Apply")
    esp.wait_state(editdirty=0, editpending=0)
    esp.page("TYPE", 3)
    esp.wait_state(filtermode=3, editdirty=1, editpending=0)
    assert min(_peak(daisy)) > 100
    esp.key("SHIFT")
    esp.softkey("Revert")
    esp.wait_state(filtermode=2, editdirty=0, editpending=0)
    assert _peak(daisy) == [0, 0]
    esp.page("TYPE", 3)
    esp.wait_state(filtermode=3, editdirty=1, editpending=0)
    assert min(_peak(daisy)) > 100
    # No further note-on occurred during the entire preview sequence.
    name = "HIL filters " + str(int(time.time()))
    request = daisy.next_request()
    _instrument(daisy, request, 5, name)
    _wait_osc(daisy, 0, completed=request, busy=0, error=0)
    assert daisy.cmd("EDIT", 0)["dirty"] == "0"
    esp.perform()
    daisy.bind_track(0, 0)
    _instrument(
        daisy,
        daisy.next_request(),
        2,
        "0:/wavex/voices/" + name + ".wxv",
    )
    _wait_osc(daisy, 0, busy=0, valid=1, zones=1)
    assert daisy.cmd("EDIT", 0)["mode"] == "3"
    esp.open_mode("Voice", "Filter")
    esp.wait_state(editready=1, filtermode=3, editdirty=0)
    esp.perform()
