"""Page routing through injected input: modes, tabs, softkeys, Shift.

Navigation is six lit MODE keys (SAMPLE VOICE PRESET SEQUENCE SYSTEM PLAY),
each opening a flat row of tabs shown in the header strip. TAB_PREV /
TAB_NEXT step the tabs (wrapping), EDIT opens the focused object's editor.
BACK pops pushed sub-pages and, at a mode's root, goes Home: the main menu
(six cards, one per mode), which is also where the device boots. The header's
Home icon opens it from anywhere.
"""

import pytest
from wavex_target import Esp32, TargetError, reset_sounds


def _tab(st):
    """The STATE `tab` value with the console's underscores read as spaces."""
    return st.get("tab", "-").replace("_", " ")


def _on_tab(title):
    return lambda have: have.replace("_", " ") == title


@pytest.mark.esp32
def test_boot_and_home_land_on_the_main_menu(at_perform):
    esp = at_perform
    esp.open_mode("System", "Diagnostics")
    esp.cmd("HOME")
    st = esp.wait_state(mode="Home", depth="1")
    assert st["page"] == "Home", st
    assert st["items"] == "6", st
    # No mode is open: every mode LED is dark, and the strip is empty.
    assert "tab" not in st, st
    esp.perform()


@pytest.mark.esp32
@pytest.mark.parametrize("mode", Esp32.MODES)
def test_main_menu_card_opens_its_mode_at_the_remembered_tab(at_perform, mode):
    esp = at_perform
    tabs = Esp32.MODE_TABS[mode]
    remembered = tabs[-1]
    esp.open_mode(mode, remembered)
    esp.home()
    esp.page("open", mode)
    st = esp.wait_state(mode=mode, depth="1")
    assert _tab(st).lower() == remembered.lower(), st
    esp.perform()


@pytest.mark.esp32
def test_home_icon_unwinds_sub_pages_and_back_goes_home(at_perform):
    esp = at_perform
    esp.open_mode("Sequence", "Patterns")
    esp.wait_state(slotready=1)
    esp.softkey("Files")
    esp.wait_state(page="Pattern_Files", depth="2")
    x, y = (int(v) for v in esp.state()["homexy"].split(","))
    esp.tap(x, y)
    esp.wait_state(mode="Home", depth="1")
    # Back on the main menu does nothing.
    esp.key("BACK")
    st = esp.wait_state(lastkey="BACK")
    assert st["mode"] == "Home" and st["depth"] == "1", st
    # Back at a mode's root goes Home, through the icon as well as the key.
    esp.open_mode("Voice", "Env")
    x, y = (int(v) for v in esp.state()["backxy"].split(","))
    esp.tap(x, y)
    esp.wait_state(mode="Home", depth="1")
    esp.perform()


@pytest.mark.esp32
def test_mode_verb_opens_each_mode_with_its_tab_row(at_perform):
    esp = at_perform
    for mode, tabs in Esp32.MODE_TABS.items():
        st = esp.open_mode(mode)
        assert st["page"] == mode, st
        assert st["depth"] == "1", st
        assert esp.tab_titles(st) == tabs, (mode, esp.tab_titles(st))
        for title in tabs:
            st = esp.open_mode(mode, title)
            assert _tab(st).lower() == title.lower(), st
    esp.perform()


@pytest.mark.esp32
def test_mode_verb_refuses_unknown_names(at_perform):
    esp = at_perform
    with pytest.raises(TargetError, match="badmode"):
        esp.cmd("MODE", "Nope")
    with pytest.raises(TargetError, match="badtab"):
        esp.cmd("MODE", "Voice", "Nope")


@pytest.mark.esp32
def test_removed_key_names_are_refused(at_perform):
    esp = at_perform
    for name in ("TRACK", "MIXER", "SETTINGS"):
        with pytest.raises(TargetError, match="badkey"):
            esp.key(name)


@pytest.mark.esp32
def test_mode_key_opens_the_last_tab_and_again_the_first(at_perform):
    esp = at_perform
    esp.open_mode("Sample", "Process")
    esp.key("PLAY")
    esp.wait_state(mode="Play")
    esp.key("SAMPLE")
    st = esp.wait_state(mode="Sample", tab="Process", depth="1")
    assert st["lastkey"] == "SAMPLE", st
    # Pressing the lit mode key again goes to the mode's first tab.
    esp.key("SAMPLE")
    esp.wait_state(mode="Sample", tab="Record")
    esp.perform()


@pytest.mark.esp32
@pytest.mark.parametrize(
    "key,mode",
    [
        ("SAMPLE", "Sample"),
        ("VOICE", "Voice"),
        ("PRESET", "Preset"),
        ("SEQUENCE", "Sequence"),
        ("SYSTEM", "System"),
        ("PLAY", "Play"),
    ],
)
def test_each_mode_key_reaches_its_mode(at_perform, key, mode):
    esp = at_perform
    esp.key(key)
    st = esp.wait_state(mode=mode, depth="1")
    assert st["page"] == mode, st
    assert st["lastkey"] == key, st
    assert esp.tab_titles(st) == Esp32.MODE_TABS[mode], st
    esp.perform()


@pytest.mark.esp32
def test_tab_keys_step_and_wrap(at_perform):
    esp = at_perform
    tabs = Esp32.MODE_TABS["Play"]
    esp.open_mode("Play", tabs[0])
    for title in tabs[1:]:
        esp.key("TAB_NEXT")
        esp.wait_state(mode="Play", tab=_on_tab(title))
    esp.key("TAB_NEXT")  # wraps to the first tab
    esp.wait_state(tab=_on_tab(tabs[0]))
    esp.key("TAB_PREV")  # and back to the last
    esp.wait_state(tab=_on_tab(tabs[-1]))
    esp.perform()


@pytest.mark.esp32
def test_tab_chips_report_geometry_and_are_tappable(at_perform):
    esp = at_perform
    st = esp.open_mode("Sample", "Record")
    assert _tab(st) == "Record", st
    st = esp.select_tab("Samples")
    assert _tab(st) == "Samples", st
    # Through the header strip itself, by touch.
    x, y = (int(v) for v in st["tab2xy"].split(","))
    esp.tap(x, y)
    esp.wait_state(tab="Edit")
    esp.select_tab("Process")
    esp.perform()


@pytest.mark.esp32
def test_back_at_a_mode_root_goes_home(at_perform):
    esp = at_perform
    for mode in Esp32.MODES:
        esp.open_mode(mode)
        esp.key("BACK")
        st = esp.wait_state(mode="Home", depth="1")
        assert st["lastkey"] == "BACK", st
    esp.perform()


@pytest.mark.esp32
def test_back_key_pops_a_pushed_sub_page(at_perform):
    esp = at_perform
    esp.open_mode("Sequence", "Patterns")
    esp.wait_state(slotready=1)
    esp.softkey("Files")
    esp.wait_state(page="Pattern_Files", depth="2")
    esp.key("BACK")
    st = esp.wait_state(page="Sequence", depth="1")
    assert st["mode"] == "Sequence" and _tab(st) == "Patterns", st
    esp.perform()


@pytest.mark.esp32
def test_no_page_has_a_back_softkey(at_perform):
    esp = at_perform
    for mode, tabs in Esp32.MODE_TABS.items():
        for title in tabs:
            st = esp.open_mode(mode, title)
            assert "Back" not in esp.softkeys(st), (mode, title)
    esp.perform()


@pytest.mark.esp32
def test_edit_key_availability_follows_the_focused_object(at_perform):
    esp = at_perform
    # Nothing to edit on the recorder.
    st = esp.open_mode("Sample", "Record")
    assert st["edit"] == "0", st
    # The Voice and Preset lists edit the cursor's object when it exists.
    cur = esp.state()
    if cur.get("cvoice", "0") != "0":
        esp.open_mode("Voice", "Voices")
        esp.wait_state(poolready=1)
        assert esp.state()["edit"] == "1"
    if cur.get("cpreset", "0") != "0":
        esp.open_mode("Preset", "Presets")
        esp.wait_state(presetready=1)
        assert esp.state()["edit"] == "1"
    # The working Pattern's slot is always used.
    esp.open_mode("Sequence", "Patterns")
    esp.wait_state(slotready=1)
    assert esp.state()["edit"] == "1"
    esp.perform()


@pytest.mark.both
@pytest.mark.sdcard
def test_edit_is_available_on_a_resident_sample(
    at_perform,
    daisy,
    sample_path,
):
    esp = at_perform
    reset_sounds(esp, daisy)
    esp.open_mode("Sample", "Samples")
    esp.page("VIEW", "Memory")
    esp.wait_state(samples="Memory")
    daisy.load_sample(7101, sample_path, timeout=30.0)
    esp.wait_state(timeout=30.0, rows=lambda n: int(n) > 0, edit="1")
    reset_sounds(esp, daisy)
    esp.perform()


@pytest.mark.esp32
def test_softkeys_are_reported_with_geometry_and_tappable(at_perform):
    esp = at_perform
    esp.open_mode("Sample", "Samples")
    esp.page("VIEW", "Memory")
    st = esp.wait_state(samples="Memory")
    keys = esp.softkeys(st)
    assert "Card" in keys, keys
    idx, enabled, pt = keys["Card"]
    assert idx == 0 and enabled and pt and pt[0] > 0 and pt[1] > 0
    # Tapping the on-screen toggle through the synthetic touch indev flips
    # the view exactly as a finger would; the label names the destination.
    esp.softkey("Card", st)
    st = esp.wait_state(samples="Card")
    assert "Memory" in esp.softkeys(st), st
    esp.softkey("Memory", st)
    esp.wait_state(samples="Memory")
    esp.perform()


@pytest.mark.esp32
def test_tab_host_reports_and_switches_tabs(at_perform):
    esp = at_perform
    st = esp.open_mode("Voice", "Voices")
    assert esp.tab_titles(st) == Esp32.MODE_TABS["Voice"], st
    st = esp.select_tab("Env")
    assert st["mode"] == "Voice", st
    st = esp.select_tab("osc")  # titles are case-insensitive
    assert _tab(st) == "Osc", st
    esp.perform()


@pytest.mark.esp32
def test_shift_is_a_sticky_modifier(at_perform):
    esp = at_perform
    esp.open_mode("Sample", "Samples")
    esp.page("VIEW", "Memory")
    esp.wait_state(samples="Memory")
    esp.key("SHIFT")
    st = esp.wait_state(shift="1")
    assert "Previous" in esp.softkeys(st), st  # the Memory view's Shift row
    esp.key("SHIFT")
    esp.wait_state(shift="0")


@pytest.mark.esp32
def test_track_verb_selects_and_reports(at_perform):
    esp = at_perform
    st = esp.track(3)
    assert st["track"] == "3"
    st = esp.wait_state(track="3", tstate=lambda s: s != "unknown")
    assert st["tstate"] in ("empty", "sample", "instrument", "loading")
    esp.track(0)
