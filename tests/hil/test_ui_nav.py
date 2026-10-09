"""Page routing through injected input: menu, tabs, softkeys, Shift."""

import pytest


@pytest.mark.esp32
def test_menu_encoder_and_select_reach_each_group(at_home):
    esp = at_home
    # Sample and Voice are their panel jump keys (depth 2); Play is a card of
    # the Play hub (depth 3: root > hub > page).
    for item, page, depth in (
        ("Sample", "Sample", "2"),
        ("Play", "Play", "3"),
        ("Voice", "Voice", "2"),
    ):
        st = esp.open_menu(item)
        assert st["page"] == page, st
        assert st["depth"] == depth, st
        esp.home()
        esp.wait_state(page="Main_Menu", depth="1")


@pytest.mark.esp32
def test_root_has_three_mode_cards_that_open_hubs(at_home):
    esp = at_home
    st = esp.state()
    assert st["items"] == "5", st
    for mode, hub in (
        ("Browse", "Browse_hub"),
        ("Edit", "Edit_hub"),
        ("Play", "Play_hub"),
    ):
        st = esp.open_hub(mode)
        assert st["page"] == hub and st["depth"] == "2", st
        # Back from a hub is the root.
        esp.key("BACK")
        esp.wait_state(page="Main_Menu", depth="1")


@pytest.mark.esp32
def test_hub_cards_reach_their_pages_and_back_returns_to_the_hub(at_home):
    esp = at_home
    for mode, card, page in (
        ("Browse", "Voices", "Voices"),
        ("Browse", "Presets", "Presets"),
        ("Browse", "Projects", "Project_Files"),
        ("Browse", "Banks", "Banks"),
        ("Play", "Mixer", "Mixer"),
        ("Play", "Play", "Play"),
        ("Edit", "Pattern", "Sequencer"),
        ("Edit", "Track", "Track_setup"),
    ):
        esp.open_hub_card(mode, card)
        esp.wait_state(page=page, depth="3")
        esp.key("BACK")
        esp.wait_state(page=f"{mode}_hub", depth="2")
    esp.home()


@pytest.mark.esp32
def test_edit_cards_are_blocked_while_the_cursor_is_empty(at_home):
    """Preset, Voice and Sample open the cursor's object; with none, Select
    stays on the hub and STATE reports the card blocked."""
    esp = at_home
    st = esp.state()
    if st.get("cvoice", "0") != "0" or st.get("cpreset", "0") != "0":
        pytest.skip("the cursor already holds a Preset or Voice")
    st = esp.open_hub_card("Edit", "Voice")
    assert st["page"] == "Edit_hub" and st["selblocked"] == "1", st
    esp.home()


@pytest.mark.esp32
def test_back_key_pops_a_page(at_home):
    esp = at_home
    esp.open_menu("Play")
    esp.key("BACK")
    esp.wait_state(page="Main_Menu", depth="1")


@pytest.mark.esp32
def test_softkeys_are_reported_with_geometry_and_tappable(at_home):
    esp = at_home
    st = esp.open_menu("Sample")
    keys = esp.softkeys(st)
    assert "Back" in keys, keys
    idx, enabled, pt = keys["Back"]
    assert enabled and pt and pt[0] > 0 and pt[1] > 0
    # Tapping the on-screen Back through the synthetic touch indev pops the
    # page exactly as a finger would.
    esp.softkey("Back", st)
    esp.wait_state(page="Main_Menu", depth="1")


@pytest.mark.esp32
def test_tab_host_reports_and_switches_tabs(at_home):
    esp = at_home
    st = esp.open_menu("Sample")
    assert st["tab"] == "Manage", st
    titles = [st.get(f"tab{i}") for i in range(4)]
    assert titles == ["Manage", "Browse", "Edit", "Record"], titles
    esp.page("TAB", "Browse")
    st = esp.wait_state(tab="Browse")
    # And through the tab bar itself, by touch.
    x, y = (int(v) for v in st["tab2xy"].split(","))
    esp.tap(x, y)
    esp.wait_state(tab="Edit")


@pytest.mark.esp32
def test_shift_is_a_sticky_modifier(at_home):
    esp = at_home
    esp.open_menu("Sample")  # Sample Manager has a shifted row (Track -/+)
    esp.key("SHIFT")
    st = esp.wait_state(shift="1")
    assert "Track -" in esp.softkeys(st), st
    esp.key("SHIFT")
    esp.wait_state(shift="0")


@pytest.mark.esp32
def test_track_verb_selects_and_reports(at_home):
    esp = at_home
    st = esp.track(3)
    assert st["track"] == "3"
    st = esp.wait_state(track="3", tstate=lambda s: s != "unknown")
    assert st["tstate"] in ("empty", "sample", "instrument", "loading")
    esp.track(0)
