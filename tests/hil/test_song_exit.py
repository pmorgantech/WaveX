"""Selected HV-005f/009 ownership checks through real UART and Project storage.

These functional checks do not establish audio timing or listening acceptance.
"""

import struct

import pytest
from test_project_files import empty_project as project_fixture  # noqa: F401


def _transport(daisy, command):
    daisy.msg(0x50, struct.pack("<BBBBHH", command, 0, 0, 0, 12000, 0))


def _hidden_step(daisy, velocity):
    daisy.msg(0x51, struct.pack("<BBBBHh", 0, 15, 63, 1, velocity, 0))


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize("exit_mode", ["natural", "stop", "play", "continue"])
def test_song_exit_keeps_last_section_and_accepts_edits(
    esp32, daisy, empty_project, exit_mode
):
    esp = esp32
    _transport(daisy, 0)
    _hidden_step(daisy, 77)
    esp.open_mode("Sequence", "Patterns")
    esp.page("SLOT", 2)
    esp.wait_state(slot=2, slotready=1, slotused=0)
    esp.page("NAME", "Song exit second")
    esp.softkey("Copy active")
    esp.wait_state(slot=2, slotready=1, slotused=1, sloterror=0)
    _hidden_step(daisy, 33)  # distinct hidden data in the first section
    esp.open_mode("Sequence", "Songs")
    esp.wait_state(songready=1, songplaying=0)
    esp.page("NAME", "Song exit ownership")
    esp.softkey("Create")
    esp.wait_state(songready=1, songlength=1)
    daisy.msg(
        0x58,
        struct.pack(
            "<IBBBBBBBBH24s",
            daisy.next_request(),
            3,  # SEQ_SONG_INSERT
            0,
            1,
            0,
            1,  # Pattern slot 2
            1 if exit_mode == "natural" else 8,
            0,
            0,
            12000,
            b"",
        ),
    )
    esp.wait_state(songready=1, songlength=2)
    if exit_mode != "natural":
        # Steps deliberately stays unready while a Song owns playback. Select
        # section 2 before Play here instead of using that editor as a position
        # monitor. Natural completion above covers the section transition.
        esp.page("SECTION", 2)
        esp.wait_state(section=2, songready=1)
        esp.softkey("Loop: off")
        esp.wait_state(sk5="Loop:_on")
    try:
        esp.softkey("Play here")
        esp.wait_state(songplaying=1)
        if exit_mode == "natural":
            esp.wait_state(songplaying=0, songready=1, timeout=12)
        else:
            # A transport command is immediately followed by a Pattern edit.
            # Use the ordered queue without waiting for exit or readback.
            _transport(daisy, {"stop": 0, "play": 1, "continue": 2}[exit_mode])
            _hidden_step(daisy, 88)
        esp.open_mode("Sequence", "Steps")
        esp.wait_state(
            seqready=1,
            seqpattern=2,
            seqplaying=int(exit_mode in ("play", "continue")),
        )
        _transport(daisy, 0)
        esp.wait_state(seqplaying=0, seqready=1)
        esp.page("LENGTH", 64)
        esp.wait_state(seqlen=64, seqready=1)
        esp.page("FOCUS", 16, 64)
        esp.wait_state(seqtrack=16, seqpage=49, seqready=1)
        esp.wait_state(seqvel=77 if exit_mode == "natural" else 88, seqready=1)
        esp.page("VELOCITY", 91)
        esp.wait_state(seqvel=91, seqready=1)
    finally:
        # Release the Song before the Project fixture retires its storage, even
        # if an assertion fails while playback still owns the Project.
        _transport(daisy, 0)
        esp.open_mode("Sequence", "Steps")
        esp.wait_state(seqplaying=0, seqready=1)
