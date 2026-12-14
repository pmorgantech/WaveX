"""Touch sequencer readback and editing on the connected boards."""

import time

import pytest


@pytest.mark.both
def test_sequencer_grid_edits_survive_navigation_and_page_boundaries(
    esp32,
    daisy,
):
    esp = esp32
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    esp.page("LENGTH", 64)
    esp.wait_state(seqready=1, seqlen=64)
    esp.page("FOCUS", 16, 64)
    before = esp.wait_state(seqready=1, seqtrack=16, seqpage=49)
    mask = int(before["seqbits"]) ^ 0x8000
    esp.page("TOGGLE")
    esp.wait_state(seqready=1, seqbits=mask)
    esp.page("VELOCITY", 77)
    esp.wait_state(seqready=1, seqvel=77)
    esp.page("PROBABILITY", 63)
    esp.wait_state(seqready=1, seqprob=63)
    esp.page("SWING", 64)
    esp.wait_state(seqready=1, seqswing=64)
    esp.page("TEMPO", 13700)
    esp.wait_state(seqready=1, seqtempo=13700)
    esp.key("PLAY_STOP")
    esp.wait_state(seqplaying=1)
    esp.perform()
    time.sleep(0.3)
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1, seqplaying=1, seqtempo=13700)
    esp.page("FOCUS", 16, 64)
    esp.wait_state(seqready=1, seqvel=77, seqprob=63, seqbits=mask)
    esp.key("PLAY_STOP")
    esp.wait_state(seqplaying=0)
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Clear row...")
    st = esp.wait_state(shift=0)
    assert "Confirm" in esp.softkeys(st), st
    esp.softkey("Confirm")
    esp.wait_state(
        seqready=1,
        seqbits=0,
        seqvel=100,
        seqprob=100,
    )
    esp.page("FOCUS", 1, 1)
    esp.wait_state(seqready=1)
    esp.page("LENGTH", 16)
    esp.wait_state(seqready=1, seqlen=16)
    esp.page("TEMPO", 12000)
    esp.wait_state(seqready=1, seqtempo=12000)
    esp.perform()


@pytest.mark.both
def test_grid_tap_toggles_once_hold_writes_locks_and_survives_exit_while_held(
    esp32, daisy
):
    """A short tap toggles a step on release; a hold (long press) enters the
    lock editor and never toggles; leaving the page while held must not
    deliver a late release to a deleted cell or toggle a second time.

    (The grid used to toggle on touch-down; since the step-hold locks a
    press that is held is a lock write, so the toggle is the release of a
    short click.)
    """
    esp = esp32
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    esp.page("FOCUS", 1, 1)
    before = esp.wait_state(seqready=1, seqtrack=1, seqpage=1, seqlocks=0)
    original = int(before["seqbits"])
    xy = esp.page("CELL", 1, 1)
    x, y = int(xy["x"]), int(xy["y"])
    try:
        # A short click toggles exactly once, on release.
        esp.cmd("TOUCH", "DOWN", x, y)
        esp.cmd("TOUCH", "UP", x, y)
        esp.wait_state(seqready=1, seqbits=original ^ 1)
        time.sleep(0.5)
        assert int(esp.state()["seqbits"]) == original ^ 1
        # A hold writes locks: the lock editor opens and the step is untouched.
        esp.cmd("TOUCH", "DOWN", x, y)
        esp.wait_state(timeout=5, holding=1, seqlocks=1)
        assert int(esp.state()["seqbits"]) == original ^ 1
        esp.cmd("TOUCH", "UP", x, y)
        esp.wait_state(holding=0)
        time.sleep(0.3)
        assert int(esp.state()["seqbits"]) == original ^ 1
        esp.softkey("Grid")
        esp.wait_state(seqlocks=0)
        # Leaving while held must not toggle a second time.
        esp.cmd("TOUCH", "DOWN", x, y)
        esp.wait_state(timeout=5, holding=1)
        esp.perform()
        esp.wait_state(mode="Play", tab="Perform")
    finally:
        esp.cmd("TOUCH", "UP", x, y)
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    esp.page("FOCUS", 1, 1)
    esp.wait_state(seqready=1, seqbits=original ^ 1)
    # Put the step back the way it was.
    esp.cmd("TOUCH", "DOWN", x, y)
    esp.cmd("TOUCH", "UP", x, y)
    esp.wait_state(seqready=1, seqbits=original)
    daisy.wait_state(underruns=0, dropped=0)
    esp.perform()
