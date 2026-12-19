"""HV-007 / HV-050 step k: Project 4.0 through the real UI, UART and SD.

A Project is its sequence plus the sounds Bank in its own folder
(voice/Preset roadmap Stage 7c). Uses a fresh bench session and unique
saves; existing card files are never overwritten. The in-memory session is
reset before and after the test. Reboot, card removal and power interruption
are deliberately separate gates. Written against the host-tested pages; not
run on hardware.
"""

import time

import pytest
from test_instrument_lfos import _lfo
from test_sequencer_tracks import _loop
from wavex_target import TargetError, reset_sounds


def _files(esp):
    # Project files are System -> Projects.
    esp.open_mode("System", "Projects")
    esp.wait_state(projectready=1)


def _asked(esp, operation, timeout=10.0):
    """Waits for the page to ask about `operation`; returns what it asks.

    A clean Project asks to confirm; one with unsaved sound or sequence
    changes asks Save / Discard / Cancel instead.
    """
    deadline = time.monotonic() + timeout
    while True:
        st = esp.state()
        if st.get("projectconfirm") == str(operation):
            return "confirm"
        if st.get("projectunsaved") == str(operation):
            return "unsaved"
        assert time.monotonic() < deadline, ("no question", operation, st)
        time.sleep(0.1)


def _load_pick(esp, name):
    """Load opens the saved-Project list; choose `name` and push it.

    The choice returns to Project Files, which then asks its question.
    """
    esp.softkey("Load")
    ready = esp.wait_state(listready=1, timeout=15)
    # Only one window of the listing is resident: seek window by window.
    count, window = int(ready["listcount"]), int(ready["listwindow"])
    for first in range(0, max(count, 1), max(window, 1)):
        if first:
            esp.page("SEEK", first)
            esp.wait_state(listready=1, timeout=15)
        try:
            esp.page("SELECT", name)
            break
        except TargetError:
            continue
    else:
        raise AssertionError(f"{name!r} not in the {count}-file list")
    esp.wait_state(listsel=name.replace(" ", "_"))
    esp.key("NAV_A_PUSH")
    esp.wait_state(tab="Projects", projectready=1, timeout=15)


def _confirmed(esp, label, operation, error=0, name=None):
    """Load / New, discarding unsaved changes if the page asks.

    Load takes the saved Project's `name` from the list.
    """
    if label == "Load":
        assert name, "Load chooses a saved Project by name"
        _load_pick(esp, name)
    else:
        esp.softkey(label)
    if _asked(esp, operation) == "unsaved":
        esp.softkey("Discard")
    else:
        esp.softkey("Confirm")
    return esp.wait_state(
        projectready=1,
        projectpending=0,
        projectbusy=0,
        projectconfirm=0,
        projecterror=error,
        timeout=45,
    )


@pytest.fixture(name="empty_project")
def empty_project(esp32, daisy):
    _files(esp32)
    _confirmed(esp32, "New", 3)
    daisy.wait_state(voices=0, streaming=0)
    # New keeps the sounds (Stage 7c): empty the Voice and Preset Pools
    # too, so every test starts with an empty Sample Pool.
    reset_sounds(esp32, daisy)
    yield
    _files(esp32)
    _confirmed(esp32, "New", 3)
    reset_sounds(esp32, daisy)
    esp32.perform()


def _track(esp, number, **expected):
    """Waits for Track `number` to read back `expected`.

    Track setup (Edit > Track) owns MIDI in, Program Change and the loaded
    state; Level/Pan/Mute (`mix*` keys) are the Mixer's (Play > Mixer).
    """
    setup = {k: v for k, v in expected.items() if not k.startswith("mix")}
    mix = {k: v for k, v in expected.items() if k.startswith("mix")}
    esp.open_mode("Sequence", "Tracks")
    esp.page("SELECT", number)
    st = esp.wait_state(trackready=1, track=number - 1, **setup)
    if mix:
        esp.open_mode("Play", "Mixer")
        esp.page("SELECT", number)
        st = esp.wait_state(mixready=1, mixtrack=number, **mix)
    return st


def _pattern(esp, **expected):
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(seqready=1)
    esp.page("LENGTH", 64)
    esp.wait_state(seqready=1, seqlen=64)
    esp.page("FOCUS", 16, 64)
    return esp.wait_state(seqready=1, seqtrack=16, **expected)


@pytest.mark.both
@pytest.mark.sdcard
def test_project_round_trip_and_failed_load_preserves_session(
    esp32, daisy, empty_project, sample_path
):
    esp = esp32
    name = "HIL P " + str(time.time_ns())[-16:]
    before = set(daisy.samples())
    daisy.load_sample(1000, sample_path)
    deadline = time.monotonic() + 30
    while not (added := set(daisy.samples()) - before):
        assert (
            time.monotonic() < deadline
        ), f"sample did not load: {sample_path}"  # noqa: E501
        time.sleep(0.1)
    sample = added.pop()
    _loop(daisy, sample)
    daisy.bind_track(0, sample)
    state = daisy.cmd("LFO", 0, 0)
    request = daisy.next_request()
    _lfo(
        daisy,
        request,
        int(state["revision"]),
        0,
        (4, 8, 0, 1, 0.01, 0.125, 0.75),
    )
    lfo = daisy.cmd("LFO", 0, 0)
    assert lfo["error"] == "0" and lfo["completed"] == str(request)
    assert lfo["rate"] == "10" and lfo["sync"] == "8"

    _track(esp, 1, trackloaded=1)
    esp.page_retry("MIDI", 3)
    esp.wait_state(trackready=1, midiin=3)
    esp.open_mode("Play", "Mixer")
    esp.page("SELECT", 1)
    for field, value, readback in (
        ("LEVEL", 3900, "mixgain"),
        ("PAN", 12000, "mixpan"),
        ("MUTE", 1, "mixmute"),
    ):
        esp.page_retry(field, value)
        esp.wait_state(mixready=1, **{readback: value})
    esp.page("SELECT", 0)
    esp.wait_state(mixready=1, mixtrack=0)
    esp.page("LEVEL", 3600)
    esp.wait_state(mixready=1, mixgain=3600)

    _pattern(esp, seqbits=0)
    for field, value, readback in (
        ("TOGGLE", None, "seqbits"),
        ("VELOCITY", 77, "seqvel"),
        ("PROBABILITY", 63, "seqprob"),
        ("SWING", 63, "seqswing"),
        ("TEMPO", 13700, "seqtempo"),
        ("LENGTH", 16, "seqlen"),
    ):
        esp.page(field, *(() if value is None else (value,)))
        esp.wait_state(
            seqready=1, **{readback: 32768 if value is None else value}
        )  # noqa: E501

    _files(esp)
    esp.page("NAME", name)
    esp.softkey("Save as...")
    esp.wait_state(
        projectready=1,
        projecterror=0,
        projectname=name.replace(" ", "_"),
        timeout=45,
    )
    # The folder holds the Project's sounds; a second Save as that name
    # never overwrites it.
    esp.softkey("Save as...")
    esp.wait_state(projectready=1, projecterror=4, timeout=45)

    for label, operation in (("New", 3), ("Load", 2)):
        if label == "Load":
            _load_pick(esp, name)
        else:
            esp.softkey(label)
        _asked(esp, operation)
        esp.softkey("Cancel")
        esp.wait_state(projectready=1, projectconfirm=0, projectunsaved=0)
    assert daisy.routing()[0] == 3
    assert daisy.cmd("LFO", 0, 0)["rate"] == "10"

    _confirmed(esp, "New", 3)
    assert all(value == "empty" for value in daisy.tracks().values())
    _track(esp, 1, trackloaded=0, midiin=1, mixmute=0)
    _files(esp)
    _confirmed(esp, "Load", 2, name=name)
    _track(esp, 1, trackloaded=1, mixgain=3900, mixpan=12000, mixmute=1)  # noqa: E501
    restored = daisy.cmd("LFO", 0, 0)
    for key in (
        "wave",
        "sync",
        "retrigger",
        "follow",
        "rate",
        "delay",
        "fade",
    ):  # noqa: E501
        assert restored[key] == lfo[key], (key, restored, lfo)
    esp.open_mode("Play", "Mixer")
    esp.page("SELECT", 0)
    esp.wait_state(mixready=1, mixtrack=0, mixgain=3600, mixsolo=0)
    esp.open_mode("Sequence", "Steps")
    esp.wait_state(
        seqready=1, seqlen=16, seqswing=63, seqtempo=13700, seqplaying=0
    )  # noqa: E501
    _pattern(esp, seqbits=32768, seqvel=77, seqprob=63)

    bindings = daisy.tracks()
    _files(esp)
    # The list only offers files that exist: a missing one is refused by
    # the Daisy when the Load is sent straight to it.
    daisy.project_load("Missing " + str(time.time_ns())[-14:])
    esp.wait_state(projectready=1, projecterror=3, timeout=45)
    assert daisy.tracks() == bindings
    _track(
        esp, 1, trackloaded=1, midiin=3, mixgain=3900, mixpan=12000, mixmute=1
    )  # noqa: E501
    _pattern(esp, seqbits=32768, seqvel=77, seqprob=63)


@pytest.mark.both
@pytest.mark.sdcard
def test_unsaved_changes_ask_save_discard_or_cancel(
    esp32, daisy, empty_project, sample_path
):
    """Load and New warn about unsaved work; Save writes in place first."""
    esp = esp32
    name = "HIL U " + str(time.time_ns())[-16:]
    before = set(daisy.samples())
    daisy.load_sample(1000, sample_path)
    deadline = time.monotonic() + 30
    while not (added := set(daisy.samples()) - before):
        assert time.monotonic() < deadline, f"no sample: {sample_path}"
        time.sleep(0.1)
    daisy.bind_track(0, added.pop())

    # Nothing saved yet: Save asks for a name, then the Load runs.
    _files(esp)
    esp.page("NAME", name)
    esp.wait_state(projectready=1, projectdirty=lambda v: int(v) != 0)
    esp.softkey("Save as...")
    esp.wait_state(
        projectready=1,
        projecterror=0,
        projectname=name.replace(" ", "_"),
        projectdirty=0,
        timeout=45,
    )

    # A sequence edit makes the Project dirty; Cancel changes nothing.
    _track(esp, 1, trackloaded=1)
    esp.page_retry("MIDI", 5)
    esp.wait_state(trackready=1, midiin=5)
    _files(esp)
    esp.wait_state(projectready=1, projectdirty=2)
    _load_pick(esp, name)
    _asked(esp, 2)
    esp.softkey("Cancel")
    esp.wait_state(projectready=1, projectunsaved=0, projectconfirm=0)
    _track(esp, 1, trackloaded=1, midiin=5)

    # Discard loads the saved Project: MIDI in is back to its saved value.
    _files(esp)
    _load_pick(esp, name)
    assert _asked(esp, 2) == "unsaved"
    esp.softkey("Discard")
    esp.wait_state(projectready=1, projecterror=0, projectdirty=0, timeout=45)
    _track(esp, 1, trackloaded=1, midiin=1)

    # Save writes the current Project in place before New replaces it.
    esp.page_retry("MIDI", 7)
    esp.wait_state(trackready=1, midiin=7)
    _files(esp)
    esp.softkey("New")
    assert _asked(esp, 3) == "unsaved"
    esp.softkey("Save")
    esp.wait_state(
        projectready=1,
        projecterror=0,
        projectunsaved=0,
        projectname="",
        timeout=60,
    )
    _confirmed(esp, "Load", 2, name=name)
    _track(esp, 1, trackloaded=1, midiin=7)
