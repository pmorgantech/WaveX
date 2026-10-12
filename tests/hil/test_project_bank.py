"""HV-016j / HV-050 step k: a Project's sounds are the Bank in its folder.

Project Save writes `<project folder>/sounds.wxb`, an ordinary Bank 4.0 of
the whole Voice and Preset Pools, beside the sequence file. Project Load
replaces the sounds with that Bank (Replace complete set) and then the
sequence. Creates unique Projects; the shared fixture removes them on success.
The existing bench session is replaced; no saved files are overwritten.
Written against the host-tested pages; not run on hardware.
"""

import time

import pytest
from test_bank_files import _as_loaded
from test_project_files import empty_project  # noqa: F401
from test_project_files import _asked, _confirmed, _files, _track
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.usefixtures("empty_project")
def test_project_load_replaces_the_sounds_with_its_folder_bank(
    esp32, daisy, sequence_samples, record_property
):
    esp = esp32
    sample, second = sequence_samples
    daisy.bind_track(0, sample)
    daisy.bind_track(1, second)
    saved_tracks = _as_loaded(daisy.tracks())  # reads back as Presets
    name = "HILPB " + str(time.time_ns())[-13:]
    record_property("project_with_sounds", name)

    # Save as writes the sounds Bank and the sequence file together.
    _files(esp)
    esp.page("NAME", name)
    esp.softkey("Save as...")
    esp.wait_state(
        projectready=1,
        projectpending=0,
        projectbusy=0,
        projecterror=0,
        projectname=name.replace(" ", "_"),
        projectdirty=0,
        timeout=60,
    )

    # New clears the sequence (the Track bindings) and keeps the sounds.
    _confirmed(esp, "New", 3)
    assert all(value == "empty" for value in daisy.tracks().values())
    _track(esp, 1, trackloaded=0)

    # Load brings the sounds back from the folder Bank, and the Tracks
    # play the same Preset slot numbers they did when saved.
    _files(esp)
    esp.page("NAME", name)
    _confirmed(esp, "Load", 2)
    assert _as_loaded(daisy.tracks()) == saved_tracks
    _track(esp, 1, trackloaded=1)

    # An edit to the sounds is unsaved work: Load asks first, and Save
    # writes the Project in place before the Load runs.
    daisy.bind_track(0, second)
    _files(esp)
    esp.page("NAME", name)
    esp.wait_state(
        projectready=1,
        projectdirty=lambda v: int(v) & 1 == 1,
        timeout=10,
    )
    esp.softkey("Load")
    assert _asked(esp, 2) == "unsaved"
    esp.softkey("Save")
    esp.wait_state(
        projectready=1,
        projectpending=0,
        projectbusy=0,
        projecterror=0,
        projectunsaved=0,
        timeout=90,
    )
    assert _as_loaded(daisy.tracks())[0] == saved_tracks[1]
    esp.perform()
