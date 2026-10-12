"""Oscillator revision checks, editing and WXI recall on the Daisy."""

import struct
import time

import pytest
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)
from wavex_target import GM_PAD_FIRST_NOTE


def _wait_osc(daisy, track, **expected):
    deadline = time.monotonic() + 15
    while True:
        state = daisy.cmd("OSC", track)
        matches = []
        for key, value in expected.items():
            matches.append(state.get(key) == str(value))
        if all(matches):
            return state
        assert time.monotonic() < deadline, state
        time.sleep(0.05)


def _wait_new(daisy, track, name, timeout=15.0):
    """Waits for a Track-addressed New to bind its Voice to `track`.

    A New reports through the Voice-create reply, not an OSC `completed`
    id: the Track reads back "instrument:<name>" once the Voice and its
    one-ref Preset exist.
    """
    want = "instrument:" + name.replace(" ", "_")[:12]
    deadline = time.monotonic() + timeout
    while True:
        if daisy.tracks()[track] == want:
            return _wait_osc(daisy, track, busy=0, valid=1, error=0)
        assert time.monotonic() < deadline, daisy.tracks()[track]
        time.sleep(0.05)


def _instrument(daisy, request, op, name="", sample=0, track=0):
    daisy.voice_op(request, op, track, name, pad_sample=sample)


def _osc(daisy, request, revision, op, playback=0, track=0):
    """MSG_VOICE_OSC_OP on the Voice `track` plays (protocol 24)."""
    slot, voice_id = daisy.voice_address(track)
    daisy.msg(
        0x6A,
        struct.pack(
            "<IIIBBBfbbBB",
            request,
            revision,
            voice_id,
            slot,
            op,
            playback,
            0.75,
            12,
            -25,
            1,
            0,
        ),
    )


@pytest.mark.daisy
@pytest.mark.sdcard
def test_oscillator_edit_revision_and_wxi_recall(daisy, sequence_samples):
    a, b = sequence_samples
    daisy.bind_track(1, a)
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    name = "HIL osc " + str(int(time.time()))
    _instrument(daisy, daisy.next_request(), 4, name)
    _wait_new(daisy, 0, name)
    request = daisy.next_request()
    _instrument(daisy, request, 7, sample=a)
    primary = _wait_osc(daisy, 0, completed=request, zones=1, error=0)
    request = daisy.next_request()
    _osc(daisy, request, int(primary["revision"]), 1)
    edited = _wait_osc(
        daisy,
        0,
        completed=request,
        error=0,
        level=750,
        coarse=12,
        fine=-25,
    )
    # Duplicate delivery cannot apply an edit twice or advance the revision.
    _osc(daisy, request, int(primary["revision"]), 1)
    assert daisy.cmd("OSC", 0)["revision"] == edited["revision"]
    # A stale revision is rejected and leaves the settings untouched.
    request = daisy.next_request()
    _osc(daisy, request, int(primary["revision"]), 1)
    stale = _wait_osc(daisy, 0, completed=request, error=1)
    assert stale["coarse"] == "12"
    # Replacing the sample keeps Track 1's voice.
    request = daisy.next_request()
    _instrument(daisy, request, 7, sample=b)
    _wait_osc(daisy, 0, completed=request, zones=1, error=0)
    assert set(daisy.samples()) == {a, b}
    daisy.wait_state(voices=1)
    daisy.note(0, GM_PAD_FIRST_NOTE)  # Track 0 holds a kit: pad 1
    daisy.wait_state(voices=2)
    request = daisy.next_request()
    _instrument(daisy, request, 5, name)
    _wait_osc(daisy, 0, completed=request, busy=0, error=0)
    daisy.bind_track(0, 0)
    daisy.wait_state(voices=1)
    _instrument(
        daisy,
        daisy.next_request(),
        2,
        "0:/wavex/voices/" + name + ".wxv",
    )
    _wait_osc(daisy, 0, valid=1, busy=0, zones=1, fine=-25)
    daisy.note(0, GM_PAD_FIRST_NOTE)
    daisy.wait_state(voices=2)


@pytest.mark.both
@pytest.mark.sdcard
def test_touch_oscillator_preview_revert_and_track_entry_preserve_instrument(
    esp32, daisy, sequence_samples, sample_path
):
    from test_load_to_track import _load_and_wait, _open_browser

    esp = esp32
    a, _ = sequence_samples
    # Seed a real last-browsed sample on another Track. Opening Instrument
    # must never silently bind it over the kit we construct below.
    esp.perform()
    esp.track(3)
    _open_browser(esp, sample_path)
    loaded = _load_and_wait(esp)
    assert int(loaded["lastid"]) > 0
    name = "HIL osc UI " + str(int(time.time()))
    _instrument(daisy, daisy.next_request(), 4, name)
    _wait_new(daisy, 0, name)
    request = daisy.next_request()
    _instrument(daisy, request, 7, sample=a)
    before = _wait_osc(daisy, 0, completed=request, zones=1, error=0)
    esp.perform()
    esp.track(0)
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, oscvalid=1, osczones=1)
    assert daisy.cmd("OSC", 0)["revision"] == before["revision"]
    esp.page("COARSE", -12)
    esp.page("FINE", 17)
    esp.wait_state(
        oscdirty=0,
        editdirty=1,
        editpending=0,
        osccoarse=-12,
        oscfine=17,
    )
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Revert")
    esp.wait_state(oscdirty=0, editdirty=0, editpending=0, osccoarse=0)
    esp.page("COARSE", -12)
    esp.page("FINE", 17)
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.wait_state(editdirty=1, editpending=0)
    esp.softkey("Apply")
    esp.wait_state(
        oscready=1,
        oscdirty=0,
        oscerror=0,
        editdirty=0,
        editpending=0,
        osccoarse=-12,
    )
    _wait_osc(daisy, 0, coarse=-12, fine=17, zones=1)
    esp.perform()
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, osccoarse=-12, oscfine=17, osczones=1)
    esp.perform()
