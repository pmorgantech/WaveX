"""Filter topology, slope and drive preview on held notes and survive WXI."""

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
def test_filter_topology_preview_revert_apply_and_save(
    esp32, daisy, sequence_samples
):  # noqa: E501
    esp = esp32
    _instrument(daisy, daisy.next_request(), 9, "HIL filter topology")
    _wait_new(daisy, 0, "HIL filter topology")
    daisy.bind_track(0, sequence_samples[0])
    _wait_osc(daisy, 0, busy=0, valid=1, zones=1)
    before = daisy.cmd("EDIT", 0)
    assert before["topology"] == "0"
    # A cutoff above Nyquist is an exact bypass on both topologies, so the
    # held note must keep sounding at the same level across the switch.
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
    esp.wait_state(editready=1, filtertopology=0)
    esp.key("SHIFT")
    esp.softkey("Apply")
    esp.wait_state(editdirty=0, editpending=0)
    daisy.note(0, 60, 127)
    daisy.wait_state(voices=1)
    assert min(_peak(daisy)) > 100
    esp.page("MODEL", 1)
    esp.wait_state(filtertopology=1, editdirty=1, editpending=0)
    assert daisy.cmd("EDIT", 0)["topology"] == "1"
    assert daisy.cmd("EDIT", 0)["mode"] == "0"
    assert min(_peak(daisy)) > 100
    esp.key("SHIFT")
    esp.softkey("Revert")
    esp.wait_state(filtertopology=0, editdirty=0, editpending=0)
    assert daisy.cmd("EDIT", 0)["topology"] == "0"
    esp.page("MODEL", 1)
    esp.wait_state(filtertopology=1, editdirty=1, editpending=0)
    # A mode edit on top must not put the SVF back.
    esp.page("TYPE", 2)
    esp.wait_state(filtermode=2, filtertopology=1, editpending=0)
    assert daisy.cmd("EDIT", 0)["topology"] == "1"
    # Slope and drive ride the same edit. The note is band-pass above
    # Nyquist here, which is silent by contract on both topologies.
    esp.page("SLOPE", 1)
    esp.wait_state(filterslope=1, editpending=0)
    esp.page("DRIVE", 500)
    esp.wait_state(filterdrive=500, filterslope=1, editpending=0)
    state = daisy.cmd("EDIT", 0)
    assert state["slope"] == "1" and state["drive"] == "500", state
    assert _peak(daisy) == [0, 0]
    esp.key("SHIFT")
    esp.softkey("Apply")
    esp.wait_state(editdirty=0, editpending=0)
    name = "HIL topology " + str(int(time.time()))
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
    state = daisy.cmd("EDIT", 0)
    assert state["topology"] == "1" and state["mode"] == "2", state
    assert state["slope"] == "1" and state["drive"] == "500", state
    esp.open_mode("Voice", "Filter")
    esp.wait_state(
        editready=1,
        filtertopology=1,
        filtermode=2,
        filterslope=1,
        filterdrive=500,
        editdirty=0,
    )
    esp.perform()
