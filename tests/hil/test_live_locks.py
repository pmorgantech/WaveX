"""Motion capture through the wire, with UI feedback and lock readback."""

import struct
import time

import pytest
from test_melodic import _notes
from test_oscillators import _instrument, _wait_new
from test_pattern_files import _back, _files, _new
from wavex_target import reset_sounds


@pytest.mark.both
def test_live_controls_capture_only_armed_track_and_playing_mode(esp32, daisy):
    esp = esp32
    # A control only reaches a Track that plays a Voice, so Track 1 gets an
    # (empty) keyboard Voice first; the Daisy drops it for an empty Track.
    reset_sounds(esp, daisy)
    _instrument(daisy, daisy.next_request(), 9, "HIL locks")
    _wait_new(daisy, 0, "HIL locks")
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    _files(esp)
    _new(esp)
    _back(esp)
    esp.page("LENGTH", 1)
    esp.wait_state(seqready=1, seqlen=1)
    _notes(esp)
    esp.page("MODE", 2)
    esp.wait_state(notesready=1, record=2)
    esp.key("PLAY_STOP")
    esp.wait_state(notesready=1, playing=1)
    previous_evictions = int(esp.state()["lockevictions"])
    try:
        for param in range(2, 7):
            daisy.msg(0x01, struct.pack("<BBH", param, 0, param * 1000))
        # `feedback` is a short pulse and the eviction count only grows, so
        # the two need not be true in the same STATE read: require both to
        # have been seen while the controls are captured.
        saw_feedback = False
        deadline = time.monotonic() + 5.0
        while True:
            st = esp.state()
            saw_feedback = saw_feedback or st.get("feedback") == "1"
            evicted = int(st["lockevictions"]) > previous_evictions
            if saw_feedback and evicted:
                break
            assert time.monotonic() < deadline, (saw_feedback, evicted, st)
            time.sleep(esp.POLL_S)
        # A control for another Track cannot overwrite the armed Track.
        daisy.msg(0x01, struct.pack("<BBH", 3, 1, 55555))
    finally:
        daisy.msg(0x50, struct.pack("<BBBBHH", 0, 0, 2, 0, 12000, 0))
    esp.wait_state(notesready=1, playing=0)
    daisy.msg(0x01, struct.pack("<BBH", 3, 0, 44444))
    esp.page("MODE", 0)
    esp.wait_state(notesready=1, record=0)
    esp.key("BACK")
    esp.wait_state(seqready=1)
    esp.softkey("Locks")
    esp.wait_state(seqready=1, seqlocks=1)
    for slot, param in enumerate(range(3, 7), 1):
        esp.page("SLOT", slot)
        esp.wait_state(
            seqready=1, lockslot=slot, lockparam=param, lockvalue=param * 1000
        )
    esp.softkey("Grid")
    esp.wait_state(seqlocks=0, seqbits=0)
    esp.perform()
    daisy.wait_state(underruns=0, dropped=0)
    reset_sounds(esp, daisy)
