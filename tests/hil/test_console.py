"""The harness itself: acks, sequence numbers, error paths, both boards."""

import pytest
from wavex_target import TargetError


@pytest.mark.esp32
def test_esp32_ping_and_unknown_verb(esp32):
    assert esp32.cmd("PING") == {}
    with pytest.raises(TargetError, match="ERR unknown"):
        esp32.cmd("NOSUCHVERB")


@pytest.mark.esp32
def test_esp32_state_has_the_navigator_basics(at_perform):
    st = at_perform.state()
    # at_perform opened Play -> Perform; boot and HOME land on the main menu.
    assert st["page"] == "Play"
    assert st["mode"] == "Play"
    assert st["tab"] == "Perform"
    assert st["depth"] == "1"
    assert "homexy" in st and "backxy" in st
    assert st["edit"] in ("0", "1")
    assert st["shift"] == "0"
    assert st["track"].isdigit()
    assert "dropped" in st


@pytest.mark.both
def test_long_ui_replies_and_short_acks_remain_complete(esp32, daisy):
    # Instrument STATE is much larger than PING. Alternate them through the
    # real console while the UI polls the backend; never retry lost replies.
    esp32.open_mode("Voice", "Osc")
    try:
        before = esp32.state()
        assert "reply_dropped" in before
        for _ in range(400):
            assert esp32.cmd("PING") == {}
            state = esp32.state()
            assert state["page"] == "Voice"
            assert state["reply_dropped"] == before["reply_dropped"]
            assert "oscmono" in state  # Tail of the long state response.
        assert daisy.probe()
    finally:
        esp32.perform()


@pytest.mark.esp32
def test_esp32_bad_arguments_are_errors_not_silence(esp32):
    with pytest.raises(TargetError, match="badkey"):
        esp32.key("NOPE")
    with pytest.raises(TargetError, match="baddelta"):
        esp32.cmd("ENC", "x")
    with pytest.raises(TargetError, match="badxy"):
        esp32.cmd("TAP", 1)
    with pytest.raises(TargetError, match="badtrack"):
        esp32.track(99)


@pytest.mark.daisy
def test_daisy_ping_state_tracks_samples(daisy):
    assert daisy.cmd("PING") == {}
    st = daisy.state()
    for key in ("voices", "underruns", "samples", "streaming", "blocks"):
        assert st[key].isdigit(), st
    tracks = daisy.tracks()
    assert sorted(tracks) == list(range(16))
    assert isinstance(daisy.samples(), list)


@pytest.mark.daisy
def test_daisy_bad_msg_is_rejected(daisy):
    with pytest.raises(TargetError, match="badtype"):
        daisy.cmd("MSG", "zz")
    with pytest.raises(TargetError, match="badhex"):
        daisy.cmd("MSG", "02", "abc")
    with pytest.raises(TargetError, match="badnote"):
        daisy.cmd("NOTE", 99, 60, 100)


@pytest.mark.daisy
def test_daisy_malformed_note_payload_does_not_crash(daisy):
    # A NoteMessage is 4 bytes; hand the dispatcher 1 and 0 and expect the
    # board to still answer afterwards - the on-target fault injection the
    # design doc wanted.
    daisy.msg(0x02, b"\x3c")
    daisy.msg(0x02, b"")
    assert daisy.cmd("PING") == {}


@pytest.mark.daisy
def test_daisy_log_level_round_trip(daisy):
    daisy.cmd("LOG", "STORAGE", "DEBUG")
    daisy.cmd("LOG", "STORAGE", "INFO")
    with pytest.raises(TargetError, match="badlog"):
        daisy.cmd("LOG", "NOSUCHMODULE", "INFO")
