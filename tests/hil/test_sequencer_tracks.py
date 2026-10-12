"""Track-addressed sequencer routing and sample retirement on real hardware."""

import struct
import time

import pytest
from wavex_target import reset_sounds


def _transport(daisy, play):
    daisy.msg(0x50, struct.pack("<BBBBHH", int(play), 0, 0, 0, 12000, 0))


def _op(daisy, op, track=0, step=0, value8=0, value16=0, value_s16=0):
    daisy.msg(
        0x51,
        struct.pack("<BBBBHh", op, track, step, value8, value16, value_s16),
    )


def _loop(daisy, sample_id, enabled=True, end=0):
    daisy.msg(
        0x3C,
        struct.pack(
            "<HBBhIIIIHHx", sample_id, enabled, 0, 0, 0, end, 0, end, 0, 0
        ),  # noqa: E501
    )


def _pattern(daisy, tracks, length=4):
    _transport(daisy, False)
    _op(daisy, 5, value16=length)
    _op(daisy, 7, value8=60)
    # Mute rows outside the fixture; reset all visible steps so previous
    # tests or bench patterns cannot add a trigger behind our assertions.
    for track in range(16):
        _op(daisy, 4, track, value8=int(track in tracks))
        for step in range(length):
            on = int(track in tracks and step == 0)
            _op(daisy, 0, track, step, on, 100)
            # Sample-bound Tracks hold keyboard Voices, so the row plays
            # note lane 0 (note 60, velocity 100, one 16th gate). Velocity 0
            # clears the lane on every other step. Protocol 20 has no
            # per-row melodic flag: the bound Voice decides.
            _op(daisy, 14, track, step, 0, (60 | 100 << 8) if on else 60, 24)


# Keep the public fixture name when other test modules import it under an
# alias.
@pytest.fixture(name="sequence_samples")
def sequence_samples(esp32, daisy, sample_path, sample_path2):
    _transport(daisy, False)
    reset_sounds(esp32, daisy)
    ids = []
    for path in (sample_path, sample_path2):
        before = set(daisy.samples())
        daisy.load_sample(1000, path)
        deadline = time.monotonic() + 20
        while not (added := set(daisy.samples()) - before):
            assert time.monotonic() < deadline, f"sample did not load: {path}"
            time.sleep(0.1)
        sample_id = added.pop()
        _loop(daisy, sample_id)
        ids.append(sample_id)
    yield ids
    _transport(daisy, False)
    reset_sounds(esp32, daisy)
    for track in range(16):
        _op(daisy, 4, track, value8=1)


@pytest.mark.daisy
@pytest.mark.sdcard
def test_four_sequence_rows_play_and_retire_their_own_tracks(
    daisy, sequence_samples
):  # noqa: E501
    tracks = (0, 1, 2, 15)
    for track in tracks:
        daisy.bind_track(track, sequence_samples[0])
    # 64 steps so the row does not come round again while the test runs.
    _pattern(daisy, tracks, length=64)
    # A gate far longer than the test: nothing ends by itself.
    for track in tracks:
        _op(daisy, 14, track, 0, 0, 60 | (100 << 8), 6000)
    bindings = daisy.tracks()
    _transport(daisy, True)
    daisy.wait_state(voices=4)
    # Live offs cannot release sequencer groups. (Stop would end them: only
    # live keys survive a Stop, so the transport keeps running here.)
    for track in tracks:
        daisy.note(track, 60, on=False)
    time.sleep(0.3)
    assert daisy.state()["voices"] == "4"
    assert daisy.tracks() == bindings
    for remaining, track in zip((3, 2, 1, 0), reversed(tracks)):
        daisy.unbind_track(track)
        daisy.wait_state(voices=remaining)
    _transport(daisy, False)


@pytest.mark.daisy
@pytest.mark.sdcard
def test_rebinding_sequence_track_preserves_another_tracks_held_note(
    daisy, sequence_samples
):
    sample_a, sample_b = sequence_samples
    daisy.bind_track(1, sample_a)
    daisy.bind_track(15, sample_a)
    _pattern(daisy, (15,))
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    _transport(daisy, True)
    daisy.wait_state(voices=lambda n: int(n) >= 2)

    daisy.unbind_track(15)
    daisy.wait_state(voices=1)
    time.sleep(
        1.1
    )  # more than two pattern cycles: retired row cannot retrigger  # noqa: E501
    assert daisy.state()["voices"] == "1"

    daisy.bind_track(15, sample_b)
    daisy.wait_state(voices=lambda n: int(n) >= 2)
    daisy.unbind_track(15)
    daisy.wait_state(voices=1)


@pytest.mark.daisy
@pytest.mark.sdcard
def test_sample_edit_refreshes_future_sequence_triggers(
    daisy, sequence_samples
):  # noqa: E501
    sample_a, sample_b = sequence_samples
    daisy.bind_track(1, sample_a)
    daisy.bind_track(15, sample_b)
    _pattern(daisy, (15,))
    daisy.note(1, 60)
    _transport(daisy, True)
    held = daisy.wait_state(voices=lambda n: int(n) >= 2)["voices"]

    # Existing looped voices keep their snapshots until released. Future hits
    # must use the edited short one-shot without restarting the transport.
    _loop(daisy, sample_b, enabled=False, end=256)
    time.sleep(1.1)
    # Existing sequencer groups belong to the scheduler; a live key-off no
    # longer releases them. New hits must finish instead of adding held loops.
    daisy.wait_state(voices=held, timeout=2)


@pytest.mark.daisy
@pytest.mark.sdcard
def test_sfz_load_refreshes_sequence_track_without_stopping_other_tracks(
    daisy, sequence_samples, sfz_path
):
    daisy.bind_track(1, sequence_samples[0])
    daisy.bind_track(15, sequence_samples[1])
    _pattern(daisy, (15,))
    daisy.note(1, 60)
    _transport(daisy, True)
    daisy.wait_state(voices=lambda n: int(n) >= 2)

    # MSG_VOICE_OP: SFZ load (op 2) onto Track 16, in the protocol-24 layout.
    daisy.voice_op(daisy.next_request(), 2, 15, sfz_path)
    deadline = time.monotonic() + 30
    while not daisy.tracks()[15].startswith("instrument:"):
        assert time.monotonic() < deadline, "SFZ import did not finish"
        time.sleep(0.2)
    # The newly loaded Instrument must retrigger without restarting transport.
    daisy.wait_state(voices=lambda n: int(n) >= 2)
    daisy.unbind_track(15)
    daisy.wait_state(voices=1)
    time.sleep(1.1)
    assert daisy.state()["voices"] == "1"
