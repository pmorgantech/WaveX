"""Track Arp stays independent of sound undo and saves with Project."""

import time

import pytest
from test_oscillators import _instrument, _wait_new, _wait_osc
from test_project_files import _confirmed, _files
from test_project_files import empty_project as empty_project_fixture  # noqa: E501,F401
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)
from wavex_target import GM_PAD_FIRST_NOTE


@pytest.mark.both
@pytest.mark.sdcard
def test_arp_edits_and_generated_voices(
    esp32,
    daisy,
    empty_project,
    sequence_samples,
):
    esp = esp32
    _instrument(daisy, daisy.next_request(), 4, "HIL Arp")
    _wait_new(daisy, 0, "HIL Arp")
    request = daisy.next_request()
    _instrument(daisy, request, 7, sample=sequence_samples[0])
    _wait_osc(daisy, 0, completed=request, error=0, zones=1)
    esp.perform()
    esp.track(0)
    esp.open_mode("Play", "Arp")
    esp.wait_state(arpready=1, arpenabled=0)
    for field, value, key in [
        (0, 1, "arpenabled"),
        (1, 3, "arpmode"),
        (3, 2, "arpoctaves"),
        (5, 1, "arplatch"),
    ]:
        esp.page("ARP", field, value)
        esp.wait_state(
            arpready=1,
            arppending=0,
            **{key: value},
        )
    assert daisy.cmd("EDIT", 0)["dirty"] == "0"
    esp.open_mode("Voice", "Filter")
    esp.wait_state(editready=1)
    esp.page("CUTOFF", 32000)
    esp.wait_state(editdirty=1, editpending=0)
    esp.key("SHIFT")
    esp.softkey("Revert")
    esp.wait_state(editdirty=0, editpending=0)
    esp.open_mode("Play", "Arp")
    esp.wait_state(
        arpready=1,
        arpenabled=1,
        arpmode=3,
        arpoctaves=2,
        arplatch=1,
    )

    name = "HIL Arp " + str(time.time_ns())[-13:]
    _files(esp)
    esp.page("NAME", name)
    esp.softkey("Save as...")
    esp.wait_state(
        projectready=1,
        projectpending=0,
        projectbusy=0,
        projecterror=0,
        projectname=name.replace(" ", "_"),
        timeout=45,
    )
    _confirmed(esp, "New", 3)
    esp.open_mode("Play", "Arp")
    esp.wait_state(arpready=1, arpenabled=0)
    _files(esp)
    esp.page("NAME", name)
    _confirmed(esp, "Load", 2)
    esp.open_mode("Play", "Arp")
    esp.wait_state(
        arpready=1,
        arpenabled=1,
        arpmode=3,
        arpoctaves=2,
        arplatch=1,
    )
    held = []
    try:
        for note in (
            GM_PAD_FIRST_NOTE,
            GM_PAD_FIRST_NOTE + 4,
            GM_PAD_FIRST_NOTE + 7,
        ):
            daisy.note(0, note, 100, True)
            held.append(note)
        # This sparse kit has only pad 1 (GM_PAD_FIRST_NOTE) assigned.
        # Observe a complete arp cycle rather than sampling once between
        # its sounding steps.
        # Listening and physical timing remain separate checks.
        daisy.wait_state(timeout=2, voices=lambda n: int(n) > 0)
    finally:
        for note in held:
            daisy.note(0, note, 0, False)
        esp.page("ARP", 0, 0)
        esp.wait_state(arpready=1, arpenabled=0, arppending=0)
