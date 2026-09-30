"""Resident capture publication/Undo and oscillator reconstruction."""

import struct
import time

import pytest
from test_key_map import open_keys


@pytest.fixture
def process_source(daisy, at_home, sample_path):
    from test_instrument_file import _op, _outcome

    daisy.msg(0x50, struct.pack("<BBBBHH", 0, 0, 0, 0, 12000, 0))
    daisy.msg(0x33, bytes(4))
    daisy.reset_samples()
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
    yield at_home, source
    for track in (0, 1):
        for note in (48, 60, 72):
            daisy.note(track, note, on=False)
    daisy.wait_state(voices=0)
    daisy.reset_samples()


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
        (6, 27700, "EII"),
        (10, 27778, "Emax"),
        (11, 32000, "DSS1"),
        (12, 30000, "Mirage"),
    ],
)
def test_capture_publish_audition_save_and_undo_preserve_shared_source(
    process_source, daisy, operation, rate, label
):
    esp, source = process_source
    mode = 2 if operation == 12 else 1
    original = daisy.cmd("SAMPLE", source)
    esp.open_menu("Instrument")
    esp.wait_state(oscready=1, osc=1, oscplayback=0)
    esp.page("PLAYBACK", mode)
    esp.wait_state(oscready=1, oscplayback=mode, editpending=0)
    esp.home()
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
    esp.home()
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
    # Processing and Undo preserve the independent reconstruction choices.
    esp.home()
    esp.open_menu("Instrument")
    esp.wait_state(oscready=1, osc=1, oscplayback=mode)
    esp.page("OSC", 2)
    esp.wait_state(oscready=1, osc=2, oscplayback=0)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize("mode", [1, 2])
def test_reconstruction_is_per_oscillator_and_sound_revert_restores_it(
    process_source, daisy, mode
):
    esp, _ = process_source
    esp.open_menu("Instrument")
    esp.wait_state(oscready=1, oscplayback=0)
    esp.page("PLAYBACK", mode)
    esp.wait_state(oscready=1, oscplayback=mode, editpending=0)
    esp.page("OSC", 2)
    esp.wait_state(oscready=1, osc=2, oscplayback=0)
    esp.page("OSC", 1)
    esp.wait_state(oscready=1, osc=1, oscplayback=mode)
    esp.key("SHIFT")
    esp.softkey("Revert", esp.wait_state(shift=1, editdirty=1))
    esp.wait_state(oscready=1, oscplayback=0, editdirty=0, editpending=0)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize("mode,label", [(1, "Held"), (2, "DOC32")])
def test_playback_mode_survives_instrument_save_load(
    process_source, daisy, mode, label
):
    from test_instrument_file import _op, _outcome, _wait_track

    esp, _ = process_source
    esp.open_menu("Instrument")
    esp.wait_state(oscready=1, oscplayback=0)
    esp.page("PLAYBACK", mode)
    esp.wait_state(oscready=1, oscplayback=mode, editpending=0)
    name = f"HIL {label} " + time.strftime("%m%d %H%M%S")
    request = _op(daisy, 0, 5, name)
    assert _outcome(daisy, 0, request) == 0
    try:
        _op(daisy, 2, 2, f"/wavex/instruments/{name}.wxi")
        assert _wait_track(daisy, 2).startswith("instrument:")
        esp.home()
        esp.track(2)
        esp.open_menu("Instrument")
        esp.wait_state(oscready=1, osc=1, oscplayback=mode)
        esp.page("OSC", 2)
        esp.wait_state(oscready=1, osc=2, oscplayback=0)
        daisy.note(2, 60)
        daisy.wait_state(voices=lambda value: int(value) >= 1)
    finally:
        daisy.note(2, 60, on=False)
        daisy.wait_state(voices=0)
        daisy.unbind_track(2)
        esp.home()
        esp.track(0)
