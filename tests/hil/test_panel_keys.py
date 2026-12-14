"""The panel's keys, injected by name: modes, softkeys, Shift, Track -/+.

Every key goes through the console's KEY verb exactly as the keypad task
posts a matrix key, so what is exercised is the InputDispatcher's key
semantics (panel-controls.md §4.3), not the matrix itself. The matrix is
verified on the Diagnostics ▸ Panel tab by hand.
"""

import pytest
from wavex_target import TargetError


@pytest.mark.esp32
def test_mode_keys_reach_each_mode(at_perform):
    esp = at_perform
    st = esp.state()
    assert st["mode"] == "Play" and st["depth"] == "1", st
    for name, mode in (
        ("SAMPLE", "Sample"),
        ("VOICE", "Voice"),
        ("PRESET", "Preset"),
        ("SEQUENCE", "Sequence"),
        ("SYSTEM", "System"),
        ("PLAY", "Play"),
    ):
        esp.key(name)
        st = esp.wait_state(mode=mode, depth="1")
        assert st["page"] == mode, st
        assert st["lastkey"] == name, st
    esp.perform()
    esp.wait_state(mode="Play", tab="Perform", depth="1")


@pytest.mark.esp32
def test_mode_key_from_a_pushed_page_unwinds_to_the_mode_root(at_perform):
    esp = at_perform
    esp.open_mode("Sequence", "Patterns")
    esp.wait_state(slotready=1)
    esp.softkey("Files")
    esp.wait_state(page="Pattern_Files", depth="2")
    # Wherever the user is, a mode key lands on that mode's root page at
    # depth 1 - nothing of the old stack survives.
    esp.key("PLAY")
    st = esp.wait_state(mode="Play", depth="1")
    assert st["page"] == "Play", st
    esp.key("BACK")  # at a mode root BACK goes Home (Stage 7e)
    st = esp.wait_state(lastkey="BACK", mode="Home", depth="1")
    assert st["lastkey"] == "BACK", st


@pytest.mark.esp32
def test_old_group_keys_no_longer_exist(at_perform):
    esp = at_perform
    for name in ("TRACK", "MIXER", "SETTINGS"):
        with pytest.raises(TargetError, match="badkey"):
            esp.key(name)


@pytest.mark.esp32
def test_softkey_by_panel_key_fires_the_labelled_action(at_perform):
    esp = at_perform
    st = esp.open_mode("Sample", "Samples")
    esp.page("VIEW", "Memory")
    st = esp.wait_state(samples="Memory")
    idx, enabled, _ = esp.softkeys(st)["Card"]
    assert enabled and idx == 0
    esp.key(f"SOFT{idx + 1}")
    # SOFT1 is the Memory / Card toggle; the label names the destination.
    esp.wait_state(samples="Card")
    esp.key("SOFT1")
    esp.wait_state(samples="Memory")


@pytest.mark.esp32
def test_empty_softkey_slot_does_nothing(at_perform):
    esp = at_perform
    esp.open_mode("Sample", "Samples")
    esp.page("VIEW", "Memory")
    esp.wait_state(samples="Memory")
    esp.key("SHIFT")
    st = esp.wait_state(shift="1")
    used = {i for i, _, _ in esp.softkeys(st).values()}
    free = next(i for i in range(6) if i not in used)
    esp.key(f"SOFT{free + 1}")
    st = esp.wait_state(lastkey=f"SOFT{free + 1}")
    # No action ran, so Shift was not consumed either.
    assert st["mode"] == "Sample" and st["shift"] == "1", st
    esp.key("SHIFT")
    esp.wait_state(shift="0")


@pytest.mark.both
def test_shift_then_softkey_fires_the_shifted_row_once(at_perform):
    esp = at_perform
    slot, bit = 8, 1 << 7  # the last Scene slot: rarely occupied
    esp.open_mode("Play", "Mixer")
    esp.page("SCENES")  # Scenes view: Shift row carries Clear...
    esp.page("SCENE", slot)
    st = esp.wait_state(scene=slot, sceneready=1)
    if not int(st["sceneused"]) & bit:
        esp.softkey("Store")
        esp.wait_state(
            sceneready=1,
            sceneused=lambda n: int(n) & bit,
            sceneerror=0,
        )
    esp.key("SHIFT")  # Clear... is the Shift row's one key
    st = esp.wait_state(shift="1")
    idx, enabled, _ = esp.softkeys(st)["Clear..."]
    assert enabled
    esp.key(f"SOFT{idx + 1}")
    # The shifted action ran once (it armed a prompt, nothing was cleared
    # yet) and Shift unstuck itself.
    st = esp.wait_state(shift="0")
    assert "Confirm clear" in esp.softkeys(st), st
    assert int(st["sceneused"]) & bit, st
    esp.softkey("Confirm clear")  # leave the slot as a fresh run finds it
    esp.wait_state(
        sceneready=1,
        sceneused=lambda n: not int(n) & bit,
        sceneerror=0,
    )


@pytest.mark.esp32
def test_track_keys_step_and_wrap(at_perform):
    esp = at_perform
    esp.track(0)
    esp.open_mode("Play", "Perform")
    esp.key("TRACK_NEXT")
    esp.wait_state(track="1")
    esp.key("TRACK_PREV")
    esp.wait_state(track="0")
    esp.key("TRACK_PREV")
    esp.wait_state(track="15")
    esp.track(0)


@pytest.mark.esp32
def test_pad_keys_are_seen_but_inert_on_a_page_without_pads(at_perform):
    esp = at_perform
    esp.open_mode("Sample", "Samples")
    for name in ("PAD1", "PAD16"):
        esp.key(name)
        st = esp.wait_state(lastkey=name)
        assert st["mode"] == "Sample" and st["depth"] == "1", st


@pytest.mark.esp32
def test_rec_arms_and_disarms_sequencer_record_from_any_page(at_perform):
    """REC is global (Stage 7b, decision 15): it arms live recording on the
    current Track from a page that has no record state of its own, lights its
    LED, and a second press disarms. It is never forwarded to the page."""
    esp = at_perform
    esp.track(0)
    st = esp.open_mode("Sample", "Samples")
    assert st["recarmed"] == "0", st
    esp.key("REC")
    st = esp.wait_state(lastkey="REC", recarmed=1)
    assert st["mode"] == "Sample" and st["depth"] == "1", st
    if st.get("ledready") == "1":
        esp.wait_state(ledrec=1)
    esp.key("REC")
    esp.wait_state(recarmed=0)
    if st.get("ledready") == "1":
        esp.wait_state(ledrec=0)


@pytest.mark.esp32
def test_play_stop_toggles_transport_from_any_page(at_perform):
    """PLAY_STOP is global (Stage 7a): it starts and stops the transport
    wherever the user is, is never forwarded to the page, and leaves REC
    alone. The transport key of the STATE reply is the Daisy's playhead."""
    esp = at_perform
    st = esp.open_mode("Sample", "Samples")
    assert st["transport"] == "0", st
    esp.key("PLAY_STOP")
    st = esp.wait_state(lastkey="PLAY_STOP", transport=1)
    assert st["mode"] == "Sample" and st["depth"] == "1", st
    esp.open_mode("Voice")
    esp.key("PLAY_STOP")
    st = esp.wait_state(transport=0)
    assert st["mode"] == "Voice", st


@pytest.mark.esp32
def test_unknown_key_name_is_refused(at_perform):
    esp = at_perform
    with pytest.raises(TargetError):
        esp.key("SOFT7")
