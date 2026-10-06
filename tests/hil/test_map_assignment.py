"""Normal-key discovery, ordered assignment and mode conversion."""

import pytest
from test_key_map import map_action, open_map
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


def _new(esp, keyboard):
    prefix = "key" if keyboard else "kit"
    map_action(esp, "New keys" if keyboard else "New kit")
    esp.wait_state(**{prefix + "view": 3})
    esp.softkey("Confirm")
    esp.wait_state(**{prefix + "view": 1})
    esp.page("NAME", "HIL easy map")
    esp.softkey("Confirm")
    return esp.wait_state(
        **{prefix + "ready": 1, prefix + "editable": 1, prefix + "view": 0}
    )


def _multiple(esp, prefix, first_sample):
    esp.softkey("Choose sample")
    esp.wait_state(**{prefix + "view": 2, prefix + "pick0": first_sample})
    esp.softkey("Multiple")
    esp.wait_state(mapmultiple=1)
    # Deliberately reverse Pool order; applying must follow the tap order.
    esp.page("CHOOSE", 2)
    esp.wait_state(mapselected=1)
    esp.page("CHOOSE", 1)
    esp.wait_state(mapselected=2)
    esp.softkey("Apply samples")
    expected = {prefix + "ready": 1, "mapbatch": 2, "mapassigned": 2}
    return esp.wait_state(**expected)


@pytest.mark.both
@pytest.mark.sdcard
def test_ordered_pad_assignment_cancel_bounds_and_mode_flip(
    esp32, daisy, sequence_samples
):
    esp = esp32
    a, b = sequence_samples
    daisy.bind_track(1, a)
    preserved = daisy.tracks()[1]
    open_map(esp, 0, False)
    _new(esp, False)
    assert esp.state()["shift"] == "0"
    _multiple(esp, "kit", a)
    esp.page("PAD", 1)
    esp.wait_state(kitsample=b)
    esp.page("PAD", 2)
    esp.wait_state(kitsample=a)
    # Cancel leaves the populated pad alone.
    esp.softkey("Choose sample")
    esp.wait_state(kitview=2)
    esp.softkey("Multiple")
    esp.wait_state(mapmultiple=1)
    esp.page("CHOOSE", 2)
    esp.wait_state(mapselected=1)
    esp.softkey("Cancel")
    esp.wait_state(kitready=1, kitview=0, kitsample=a)
    # Two choices do not fit starting at pad 16.
    esp.page("PAD", 16)
    esp.softkey("Choose sample")
    esp.wait_state(kitview=2)
    esp.softkey("Multiple")
    esp.wait_state(mapmultiple=1)
    esp.page("CHOOSE", 1)
    esp.page("CHOOSE", 2)
    esp.wait_state(mapselected=2, sk5en=0)
    esp.softkey("Cancel")
    esp.wait_state(kitview=0)
    esp.softkey("Use Keys")
    esp.wait_state(kitview=4)
    esp.softkey("Use Keys")
    esp.wait_state(page="Key_Map", keyready=1, keyeditable=1, keysample=b)
    esp.page("ZONE", 2)
    esp.wait_state(keysample=a, keylo=61, keyhi=61)
    assert daisy.tracks()[1] == preserved
    assert set(daisy.samples()) == {a, b}
    assert esp.state()["shift"] == "0"
    esp.home()


@pytest.mark.both
@pytest.mark.sdcard
def test_keymap_spread_and_second_oscillator_pad_assignment(
    esp32, daisy, sequence_samples
):
    esp = esp32
    a, b = sequence_samples
    open_map(esp, 0)
    _new(esp, True)
    _multiple(esp, "key", a)
    esp.page("ZONE", 1)
    esp.wait_state(keysample=b, keylo=0, keyhi=63, rootnote=31)
    esp.page("ZONE", 2)
    esp.wait_state(keysample=a, keylo=64, keyhi=127, rootnote=95)
    # The first map survives second-oscillator assignment and conversion.
    open_map(esp, 0, False, oscillator=2)
    _multiple(esp, "kit", a)
    esp.page("PAD", 1)
    esp.wait_state(kitsample=b, maposc=2)
    esp.page("PAD", 2)
    esp.wait_state(kitsample=a)
    open_map(esp, 0, False, oscillator=1)
    esp.page("PAD", 1)
    esp.wait_state(kitsample=b, maposc=1)
    esp.page("PAD", 2)
    esp.wait_state(kitsample=a)
    assert set(daisy.samples()) == {a, b}
    assert esp.state()["shift"] == "0"
    esp.home()
