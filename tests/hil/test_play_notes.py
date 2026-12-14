"""Sustained Play touch notes survive latch refreshes and release correctly."""

import time

import pytest
from test_oscillators import _instrument, _wait_new, _wait_osc
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize(
    "view,point,other_view,other_point",
    [
        ("Pads", (130, 185), "Keys", (40, 500)),
        ("Keys", (40, 500), "Pads", (130, 185)),
    ],
    ids=["pads", "keys"],
)
def test_play_touch_latch_transpose_and_exit_release_notes(
    esp32, daisy, sequence_samples, view, point, other_view, other_point
):
    # The fixture loops a short resident sample so a missing note-off cannot
    # pass just because a one-shot finished. These coordinates were verified
    # against the fixed 1280x720 Play layout on the bench; assumed unchanged
    # by the Stage 7d header strip (re-verify on hardware).
    _instrument(daisy, daisy.next_request(), 9, "HIL Play touch")
    _wait_new(daisy, 0, "HIL Play touch")
    daisy.bind_track(0, sequence_samples[0])
    _wait_osc(daisy, 0, busy=0, valid=1, zones=1)
    esp = esp32
    esp.perform()
    esp.track(0)
    esp.open_mode("Play", "Perform")
    esp.page("VIEW", view)
    esp.wait_state(view=view)
    time.sleep(0.3)
    try:
        esp.cmd("TOUCH", "DOWN", *point)
        daisy.wait_state(voices=1)
        time.sleep(0.7)
        daisy.wait_state(voices=1)
        esp.cmd("TOUCH", "UP", *point)
        daisy.wait_state(voices=0)

        esp.softkey("Latch On")
        esp.wait_state(sk5="Latch_Off")
        esp.tap(*point)
        daisy.wait_state(voices=1)
        time.sleep(0.7)
        daisy.wait_state(voices=1)
        esp.tap(*point)
        daisy.wait_state(voices=0)

        esp.tap(*point)
        daisy.wait_state(voices=1)
        esp.enc(-1)  # NAV_A: wraps from CUTOFF to the SEMI field
        esp.enc_b(1)  # NAV_B: transpose up a semitone
        daisy.wait_state(voices=0)
        esp.tap(*point)
        daisy.wait_state(voices=1)
        esp.page("VIEW", other_view)
        esp.wait_state(view=other_view)
        daisy.wait_state(voices=0)
        esp.tap(*other_point)
        daisy.wait_state(voices=1)
        esp.softkey("Latch Off")
        daisy.wait_state(voices=0)

        esp.cmd("TOUCH", "DOWN", *other_point)
        daisy.wait_state(voices=1)
        esp.home()  # leaving Play (to the main menu) releases a held touch
        daisy.wait_state(voices=0)
        esp.cmd("TOUCH", "UP", *other_point)
        esp.open_mode("Play", "Perform")
        esp.wait_state(mode="Play", tab="Perform")
        daisy.wait_state(voices=0, underruns=0, dropped=0)
    finally:
        esp.cmd("TOUCH", "UP", *other_point)
        esp.perform()
