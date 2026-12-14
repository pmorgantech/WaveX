"""Resident capture publication/Undo and oscillator reconstruction."""

import struct
import time

import pytest
from test_key_map import open_keys
from wavex_target import reset_sounds


@pytest.fixture
def process_source(daisy, at_perform, sample_path):
    from test_instrument_file import _op, _outcome

    daisy.msg(0x50, struct.pack("<BBBBHH", 0, 0, 0, 0, 12000, 0))
    daisy.msg(0x33, bytes(4))
    reset_sounds(at_perform, daisy)
    # Sample replacement intentionally retains oscillator settings. Claim a
    # fresh sound per case instead of depending on earlier tests' modes.
    for track in (0, 1):
        request = _op(daisy, track, 9, "HIL Capture")
        assert _outcome(daisy, track, request) == 0
        daisy.unbind_track(track)
    before = set(daisy.samples())
    daisy.load_sample(701, sample_path)
    deadline = time.monotonic() + 15
    while not (added := set(daisy.samples()) - before):
        assert time.monotonic() < deadline
        time.sleep(0.05)
    source = added.pop()
    frames = int(daisy.cmd("SAMPLE", source)["frames"])
    assert frames >= 256
    geometry = (0, frames, 0, frames)
    daisy.msg(
        0x3C,
        struct.pack("<HBBhIIIIHHx", source, 1, 0, 0, *geometry, 0, 0),
    )
    daisy.bind_track(0, source)
    daisy.bind_track(1, source)
    yield at_perform, source
    for track in (0, 1):
        for note in (48, 60, 72):
            daisy.note(track, note, on=False)
    daisy.wait_state(voices=0)
    reset_sounds(at_perform, daisy)


def open_process(esp, source):
    open_keys(esp, 0)
    esp.wait_state(keysample=source)
    esp.key("SHIFT")
    esp.softkey("Process", esp.wait_state(shift=1))
    return esp.wait_state(
        page="Process_sample", processsample=source, processbusy=0, sk3en=1
    )


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize(
    "operation,rate,label",
    [
        (6, 27778, "EII"),
        (10, 27778, "Emax"),
        (11, 32000, "DSS1"),
        (12, 29412, "Mirage"),
        (16, 32000, "DSS1_6"),
        (22, 41667, "Emax42"),
        (25, 16000, "DSS1_16"),
    ],
)
def test_capture_publish_audition_save_and_undo_preserve_shared_source(
    process_source, daisy, operation, rate, label
):
    esp, source = process_source
    mode = 2 if operation == 12 else 1
    original = daisy.cmd("SAMPLE", source)
    esp.track(0)
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, oscplayback=0)
    esp.page("PLAYBACK", mode)
    esp.wait_state(oscready=1, oscplayback=mode, editpending=0)
    esp.perform()
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    open_process(esp, source)
    esp.page("PROCESS", operation)
    done = esp.wait_state(
        timeout=120,
        processsample=lambda value: int(value) != source,
        processbusy=0,
        processundo=1,
        processdirty=1,
        processerror=0,
    )
    result = int(done["processsample"])
    meta = daisy.cmd("SAMPLE", result)
    assert int(meta["rate"]) == rate
    frames, source_rate = int(original["frames"]), int(original["rate"])
    expected_frames = (frames * rate + source_rate // 2) // source_rate
    assert int(meta["frames"]) == expected_frames
    assert daisy.cmd("SAMPLE", source) == original
    assert daisy.tracks()[1] == f"sample:{source}"
    # Publication never stops the other Track's sounding source.
    for note in (48, 60, 72):
        daisy.note(0, note)
        daisy.wait_state(voices=lambda value: int(value) >= 2)
        daisy.note(0, note, on=False)
    name = f"HIL {label} " + time.strftime("%m%d %H%M%S")
    esp.page("SAVE", name)
    esp.wait_state(processbusy=0, processdirty=0, processerror=0, timeout=60)
    # Navigation retains the single Undo point.
    esp.perform()
    open_process(esp, result)
    esp.softkey("Undo")
    esp.wait_state(processsample=source, processundo=0, processerror=0)
    assert daisy.tracks()[0] == f"sample:{source}"
    assert daisy.cmd("SAMPLE", source) == original
    daisy.note(1, 60, on=False)
    daisy.wait_state(voices=0)
    daisy.unload_sample(result)
    before = set(daisy.samples())
    daisy.load_sample(702, f"/wavex/edits/{name}.wav")
    deadline = time.monotonic() + 15
    while not (loaded := set(daisy.samples()) - before):
        assert time.monotonic() < deadline
        time.sleep(0.05)
    restored = daisy.cmd("SAMPLE", loaded.pop())
    for key in ("rate", "frames", "start", "end", "ls", "le"):
        assert restored[key] == meta[key]
    # Processing and Undo preserve the reconstruction choice.
    esp.perform()
    esp.track(0)
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, oscplayback=mode)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize("mode", [1, 2, 3, 8])
def test_reconstruction_sound_revert_restores_it(process_source, daisy, mode):
    esp, _ = process_source
    esp.track(0)
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, oscplayback=0)
    esp.page("PLAYBACK", mode)
    esp.wait_state(oscready=1, oscplayback=mode, editpending=0)
    esp.softkey("Revert", esp.wait_state(editdirty=1))
    esp.wait_state(oscready=1, oscplayback=0, editdirty=0, editpending=0)


def _pick_playback(esp, current, target):
    """Opens the Playback picker, turns to `target` and pushes to use it."""
    esp.softkey("Playback...")
    esp.wait_state(page="Playback", pick=current, pickcur=current)
    esp.enc(target - current)
    esp.wait_state(pick=target, pickcur=current)
    esp.key("NAV_A_PUSH")
    esp.wait_state(oscready=1, oscplayback=target, editpending=0)


@pytest.mark.both
@pytest.mark.sdcard
def test_dss1_resolution_via_the_picker(process_source, daisy):
    # DSS-1's DAC resolution shares the playback byte: 4..8 = 12..6 bits.
    esp, _ = process_source
    esp.track(0)
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, oscplayback=0)
    esp.page("PLAYBACK", 4)
    esp.wait_state(oscready=1, oscplayback=4, editpending=0)
    for current, mode in [(4, 5), (5, 6), (6, 7), (7, 8), (8, 4)]:
        _pick_playback(esp, current, mode)
    esp.softkey("Revert")
    esp.wait_state(oscready=1, oscplayback=0, editdirty=0, editpending=0)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize(
    "mode,label", [(1, "Held"), (2, "DOC32"), (3, "EII"), (8, "DSS1_6")]
)
def test_playback_mode_survives_instrument_save_load(
    process_source, daisy, mode, label
):
    from test_instrument_file import _op, _outcome, _wait_track

    esp, _ = process_source
    esp.track(0)
    esp.open_mode("Voice", "Osc")
    esp.wait_state(oscready=1, oscplayback=0)
    esp.page("PLAYBACK", mode)
    esp.wait_state(oscready=1, oscplayback=mode, editpending=0)
    name = f"HIL {label} " + time.strftime("%m%d %H%M%S")
    request = _op(daisy, 0, 5, name)
    assert _outcome(daisy, 0, request) == 0
    try:
        _op(daisy, 2, 2, f"/wavex/voices/{name}.wxv")
        assert _wait_track(daisy, 2).startswith("instrument:")
        esp.perform()
        esp.track(2)
        esp.open_mode("Voice", "Osc")
        esp.wait_state(oscready=1, oscplayback=mode)
        daisy.note(2, 60)
        daisy.wait_state(voices=lambda value: int(value) >= 1)
    finally:
        daisy.note(2, 60, on=False)
        daisy.wait_state(voices=0)
        daisy.unbind_track(2)
        esp.perform()
        esp.track(0)


@pytest.mark.both
@pytest.mark.sdcard
def test_ab_swaps_versions_without_cutting_notes(process_source, daisy):
    esp, source = process_source
    open_process(esp, source)
    esp.page("PROCESS", 12)  # Mirage-inspired
    done = esp.wait_state(
        timeout=120,
        processsample=lambda value: int(value) != source,
        processbusy=0,
        processab=2,
        processerror=0,
    )
    result = int(done["processsample"])
    # The bound copy stays editable; a pair lease would refuse the trim.
    half = int(daisy.cmd("SAMPLE", result)["frames"]) // 2
    trim = (result, 1, 0, 0, 0, half, 0, half, 0, 0)
    daisy.msg(0x3C, struct.pack("<HBBhIIIIHHx", *trim))
    assert int(daisy.cmd("SAMPLE", result)["end"]) == half
    # A held note on the other Track must survive every swap: a leased
    # version is not garbage, so the retirement collector stops nothing.
    daisy.note(1, 60)
    daisy.wait_state(voices=lambda value: int(value) >= 1)
    for _ in range(3):
        esp.softkey("Hear original")
        on_original = dict(processsample=source, processab=1, processundo=1)
        esp.wait_state(processerror=0, **on_original)
        assert daisy.tracks()[0] == f"sample:{source}"
        esp.softkey("Hear processed")
        esp.wait_state(processsample=result, processab=2, processerror=0)
        assert daisy.tracks()[0] == f"sample:{result}"
    time.sleep(0.6)  # two collector passes
    assert int(daisy.state()["voices"]) >= 1
    daisy.note(1, 60, on=False)
    daisy.wait_state(voices=0)
    esp.softkey("Hear original")
    esp.wait_state(processsample=source, processab=1)
    esp.softkey("Undo")
    dropped = dict(processsample=source, processab=0, processundo=0)
    esp.wait_state(processerror=0, **dropped)
    deadline = time.monotonic() + 10
    while result in set(daisy.samples()):  # the dropped copy is freed
        assert time.monotonic() < deadline
        time.sleep(0.1)
