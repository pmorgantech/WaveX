"""Keyboard zone editing, staged ranges and WXI recall on both boards."""

import time

import pytest
from test_sequencer_tracks import _op, _pattern
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


def _is_keys(state):
    """Voice > Map shows the Key map when STATE carries key* fields."""
    return "keyready" in state


def open_map(esp, track, keyboard=True):
    """Voice > Map on `track`'s Voice, in the Keys or Pads view.

    A Track with nothing on it has no cursor Voice: the page then reads
    nothing (`*ready` stays 0), Use Keys / Use Pads just switches the view
    and Shift > New keys... / New drum kit... creates the Voice.
    """
    esp.perform()
    esp.track(track)
    esp.open_mode("Voice", "Map")
    deadline = time.monotonic() + 5
    while True:
        state = esp.state()
        prefix = "key" if _is_keys(state) else "kit"
        no_voice = state.get("cvoice") == "0"
        if state.get(prefix + "ready") == "1" or no_voice:
            break
        assert time.monotonic() < deadline, state
        time.sleep(0.05)
    if _is_keys(state) != keyboard and not no_voice:
        # A bound Voice's map follows that Voice's own kind once it loads (the
        # tab rebuilds as the other kind, and Use Pads / Use Keys is disabled
        # until then); give it a moment before forcing the view.
        deadline = time.monotonic() + 3
        while _is_keys(state) != keyboard and time.monotonic() < deadline:
            time.sleep(0.05)
            state = esp.state()
    if _is_keys(state) != keyboard:
        action = "Use Pads" if not keyboard else "Use Keys"
        esp.softkey(action)
        state = esp.state()
        # Conversion confirms; an empty map changes view directly.
        deadline = time.monotonic() + 5
        view = state.get(prefix + "view")
        while _is_keys(state) != keyboard and view != "4":
            assert time.monotonic() < deadline, state
            time.sleep(0.05)
            state = esp.state()
            view = state.get(prefix + "view")
        if _is_keys(state) != keyboard:
            esp.softkey(action)
    prefix = "key" if keyboard else "kit"
    if no_voice:
        return esp.wait_state(**{"keyview" if keyboard else "kitview": 0})
    return esp.wait_state(**{prefix + "ready": 1})


def open_keys(esp, track):
    return open_map(esp, track, True)


def load_saved_voice(esp, name, track, slot=128):
    """Brings the saved Voice file `name` back onto Track `track`.

    The Voice browser only fills an empty Voice Pool slot now: Voice >
    Voices > Import... > From file... puts the file into `slot`, then
    Assign... puts it on the Track (a one-ref bridge Preset), and the Voice
    editors follow the Track the way they followed a Load.
    """
    esp.perform()
    esp.import_voice(f"/wavex/voices/{name}.wxv", slot)
    esp.assign_voice(slot, track)
    deadline = time.monotonic() + 15
    while esp.daisy.tracks()[track] == "empty":
        assert time.monotonic() < deadline, f"Track {track} was not bound"
        time.sleep(0.2)


def map_action(esp, label):
    """Presses `label` on the Map page's Shift row (rename, save copy,
    clear and the New Voice actions live there; the Actions overlay is
    gone). A tap on a key that is still disabled (the page is reading its
    Voice) is dropped, so drop Shift and retry until the key is enabled.
    """
    deadline = time.monotonic() + 8.0
    while True:
        esp.key("SHIFT")
        state = esp.wait_state(shift=1)
        entry = esp.softkeys(state).get(label)
        if entry and entry[1]:
            break
        esp.key("SHIFT")
        esp.wait_state(shift=0)
        assert time.monotonic() < deadline, esp.state()
        time.sleep(0.3)
    esp.softkey(label, state)


def stage(esp, **values):
    for field, value in values.items():
        esp.page(field, value)
    esp.wait_state(keydirty=1)
    esp.softkey("Apply")
    return esp.wait_state(keyready=1, keydirty=0, keyerror=0)


@pytest.mark.both
@pytest.mark.sdcard
def test_key_map_velocity_split_staging_and_saved_recall(
    esp32, daisy, sequence_samples
):
    esp = esp32
    a, b = sequence_samples
    daisy.bind_track(1, a)
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    open_keys(esp, 0)
    map_action(esp, "New keys...")
    esp.wait_state(keyview=3)
    esp.softkey("Confirm")
    esp.wait_state(keyview=1)
    name = "HIL keys " + str(int(time.time()))
    esp.page("NAME", name)
    esp.softkey("Confirm")
    esp.wait_state(keyready=1, keyeditable=1, keyname=name.replace(" ", "_"))
    assert daisy.state()["voices"] == "1"
    # Build a sparse split using first and last slots.
    for zone, choice, lo, hi in [(1, 1, 1, 63), (32, 2, 64, 127)]:
        esp.page("ZONE", zone)
        esp.wait_state(keyzone=zone)
        esp.softkey("Choose sample")
        esp.wait_state(keyview=2, keypick0=a)
        esp.page("CHOOSE", choice)
        esp.wait_state(keyready=1, keysample=a if choice == 1 else b)
        stage(esp, KEYLO=48, KEYHI=72, VELLO=lo, VELHI=hi, ROOT=60)
    # Touch edits do not reach the engine until Apply.
    esp.page("KEYLO", 61)
    esp.wait_state(keydirty=1, keylo=61)
    daisy.note(0, 60, 100)
    daisy.wait_state(voices=2)
    daisy.note(0, 60, on=False)
    daisy.wait_state(voices=1)
    esp.softkey("Revert")
    esp.wait_state(keydirty=0, keylo=48)
    # Both inclusive sides resolve exactly one voice, never both layers.
    for velocity in (1, 63, 64, 127):
        daisy.note(0, 60, velocity)
        daisy.wait_state(voices=2)
        daisy.note(0, 60, on=False)
        daisy.wait_state(voices=1)
    for note in (47, 73):
        daisy.note(0, note, 100)
        time.sleep(0.12)
        assert daisy.state()["voices"] == "1"
    # New range affects future triggers; an existing held voice survives.
    daisy.note(0, 60, 100)
    daisy.wait_state(voices=2)
    stage(esp, KEYLO=61)
    assert daisy.state()["voices"] == "2"
    daisy.note(0, 60, on=False)
    daisy.wait_state(voices=1)
    daisy.note(0, 60, 100)
    time.sleep(0.12)
    assert daisy.state()["voices"] == "1"
    # That press fired nothing (60 is below the range), but its release is
    # still owed: an off frees the OLDEST unreleased press of a pitch, so a
    # press left open would swallow the next off for note 60 on this Track.
    daisy.note(0, 60, on=False)
    stage(esp, KEYLO=48)
    map_action(esp, "Save copy...")
    esp.wait_state(keyview=1)
    esp.softkey("Confirm")
    esp.wait_state(keyready=1, keyerror=0, timeout=10)
    daisy.expect_log(rf"WXV_SAVE: wrote '[^']*{name}\.wxv'", timeout=20)
    load_saved_voice(esp, name, 2)
    open_keys(esp, 2)
    esp.wait_state(
        keyname=name.replace(" ", "_"),
        keysample=a,
        keylo=48,
        keyhi=72,
        vello=1,
        velhi=63,
    )
    esp.page("ZONE", 32)
    esp.wait_state(
        keyzone=32,
        keyfirst=25,
        keysample=b,
        keylo=48,
        keyhi=72,
        vello=64,
        velhi=127,
        rootnote=60,
    )
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Clear zone")
    esp.wait_state(keyready=1, keysample=0)
    assert a in daisy.samples() and b in daisy.samples()
    # Clearing the copy leaves the original Track's high-velocity layer.
    daisy.note(0, 60, 100)
    daisy.wait_state(voices=2)
    daisy.note(0, 60, on=False)
    daisy.wait_state(voices=1)
    # The touch grid resolves the saved low-velocity zone on the backend.
    _pattern(daisy, (2,), length=4)
    _op(daisy, 14, 2, 0, 0, 60 | (64 << 8), 24)  # lane 0: note 60, vel 64
    esp.open_mode("Sequence", "Steps")
    esp.page("FOCUS", 3, 1)
    esp.wait_state(seqready=1)
    esp.key("PLAY_STOP")
    esp.wait_state(seqplaying=1)
    time.sleep(0.7)
    assert daisy.state()["voices"] == "1"
    _op(daisy, 14, 2, 0, 0, 60 | (63 << 8), 24)  # lane 0: note 60, vel 63
    daisy.wait_state(voices=2)
    esp.key("PLAY_STOP")
    esp.wait_state(seqplaying=0)
    daisy.note(2, 60, on=False)
    daisy.wait_state(voices=1)
    esp.perform()


@pytest.mark.both
@pytest.mark.sdcard
def test_key_map_ranges_and_wxi_recall(esp32, daisy, sequence_samples):
    from test_oscillators import _instrument, _wait_osc

    esp = esp32
    a, _ = sequence_samples
    open_keys(esp, 0)
    map_action(esp, "New keys...")
    esp.wait_state(keyview=3)
    esp.softkey("Confirm")
    esp.wait_state(keyview=1)
    name = "HIL keys " + str(int(time.time()))
    esp.page("NAME", name)
    esp.softkey("Confirm")
    esp.wait_state(keyready=1, keyeditable=1)
    esp.wait_state(keyready=1, keysample=0)
    esp.softkey("Choose sample")
    esp.wait_state(keyview=2, keypick0=a)
    esp.page("CHOOSE", 1)
    esp.wait_state(keyready=1, keysample=a)
    stage(esp, KEYLO=48, KEYHI=60, VELLO=1, VELHI=127, ROOT=60)
    map_action(esp, "Save copy...")
    esp.wait_state(keyview=1)
    esp.softkey("Confirm")
    esp.wait_state(keyready=1, keyerror=0, timeout=10)
    daisy.expect_log(rf"WXV_SAVE: wrote '[^']*{name}\.wxv'", timeout=20)
    esp.perform()
    daisy.bind_track(0, 0)
    _instrument(
        daisy,
        daisy.next_request(),
        2,
        "0:/wavex/voices/" + name + ".wxv",
    )
    _wait_osc(daisy, 0, valid=1, busy=0, zones=1)
    open_keys(esp, 0)
    esp.wait_state(keyready=1, keysample=a, keylo=48, keyhi=60)
    for note in (48, 60):
        daisy.note(0, note, 100)
        daisy.wait_state(voices=1)
        daisy.note(0, note, on=False)
        daisy.wait_state(voices=0)
    for note in (47, 61):
        daisy.note(0, note, 100)
        time.sleep(0.12)
        assert daisy.state()["voices"] == "0"
    esp.perform()
