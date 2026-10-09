"""Touch kit creation, sparse pad assignment and SD save/reload."""

import struct
import time

import pytest
from test_key_map import map_action, open_map
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)


@pytest.mark.both
@pytest.mark.sdcard
def test_touch_kit_save_reload_preserves_samples_and_other_tracks(
    esp32, daisy, sequence_samples
):
    esp = esp32
    a, _ = sequence_samples
    daisy.bind_track(1, a)
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    esp.track(0)
    open_map(esp, int(esp.state()["track"]), False)
    esp.wait_state(page="Pad_Map", kitready=1)
    map_action(esp, "New kit")
    esp.wait_state(kitview=3)
    esp.softkey("Confirm")
    esp.wait_state(kitview=1)
    name = "HIL kit " + str(int(time.time()))
    esp.page("NAME", name)
    esp.softkey("Confirm")
    esp.wait_state(
        kitready=1,
        kiteditable=1,
        kitview=0,
        kitname=name.replace(" ", "_"),
    )
    assert daisy.state()["voices"] == "1"
    esp.page("PAD", 16)
    esp.softkey("Choose sample")
    esp.wait_state(kitview=2, kitpick0=a)
    esp.page("CHOOSE", 1)
    esp.wait_state(kitready=1, kitpad=16, kitsample=a)
    esp.page("CHOKE", 1)
    esp.wait_state(kitready=1, kitchoke=1)
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Sound")
    esp.wait_state(
        page="Pad_Sound", soundready=1, soundvalid=1, soundpad=16, soundown=0
    )
    for field, value in [
        ("CUTOFF", 1200),
        ("ATTACK", 7),
        ("DECAY", 250),
        ("SUSTAIN", 350),
    ]:
        esp.page(field, value)
        esp.wait_state(soundready=1, soundown=1, **{field.lower(): value})
    assert daisy.state()["voices"] == "1"
    esp.softkey("Pad -")
    esp.wait_state(soundready=1, soundvalid=0, soundpad=15)
    esp.softkey("Pad +")
    esp.wait_state(
        soundready=1,
        soundvalid=1,
        soundpad=16,
        soundown=1,
        cutoff=1200,
    )
    esp.softkey("Back")
    esp.wait_state(page="Pad_Map", kitready=1, kitpad=16)
    map_action(esp, "Save copy")
    esp.wait_state(kitview=1)
    esp.softkey("Confirm")
    esp.wait_state(kitready=1, kitview=0, kiterror=0, timeout=10)
    map_action(esp, "Save copy")
    esp.wait_state(kitview=1)
    esp.softkey("Confirm")
    esp.wait_state(kitready=1, kiterror=9, timeout=10)
    # Recall the saved copy through the actual Instrument Browser.
    esp.track(2)
    esp.home()
    esp.open_menu("Project")
    esp.softkey("Assign")
    esp.wait_state(page="Voice_Browser")
    esp.softkey("Saved")
    esp.wait_state(dir="/wavex/voices", entries=lambda n: int(n) > 1)
    esp.select_file(name + ".wxv")
    esp.wait_state(
        sel=(name + ".wxv").replace(" ", "_"),
        sk2="Load",
        sk2en=1,
        timeout=15,
    )
    previous_target = daisy.tracks()[2]
    esp.softkey("Load")
    esp.wait_state(picker=1, sk0="Cancel")
    esp.softkey("Cancel")
    esp.wait_state(picker=0)
    assert daisy.tracks()[2] == previous_target
    esp.softkey("Load")
    esp.wait_state(picker=1, sk0="Cancel")
    esp.softkey("Load")
    esp.wait_state(timeout=15, status="Voice_loaded")
    esp.home()
    open_map(esp, int(esp.state()["track"]), False)
    esp.wait_state(
        kitready=1,
        kiteditable=1,
        kitview=0,
        kitname=name.replace(" ", "_"),
    )
    esp.page("PAD", 16)
    esp.wait_state(kitready=1, kitsample=a, kitchoke=1)
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Sound")
    esp.wait_state(
        page="Pad_Sound",
        soundready=1,
        soundown=1,
        cutoff=1200,
        attack=7,
        decay=250,
        sustain=350,
    )
    esp.softkey("Inherit")
    esp.wait_state(
        soundready=1, soundown=0, cutoff=20000, attack=1, decay=50, sustain=800
    )
    esp.softkey("Back")
    esp.wait_state(page="Pad_Map", kitready=1)
    esp.page("PAD", 1)
    esp.wait_state(kitsample=0)
    # The selected pad audition reaches its sample end.
    daisy.wait_state(voices=1)
    esp.home()

    # A kit with only Pad 16 populated must be silent on a Pad 1 step, then
    # sequence Pad 16 when the pads x steps grid adds that pad to the step.
    for track in range(16):
        daisy.msg(
            0x51,
            struct.pack("<BBBBHh", 4, track, 0, int(track == 2), 0, 0),
        )
    daisy.msg(0x51, struct.pack("<BBBBHh", 10, 2, 0, 0, 0, 0))
    esp.open_menu("Sequencer")
    esp.page("FOCUS", 3, 1)
    esp.wait_state(seqready=1, seqkit=1, seqpads=0)
    esp.page("LENGTH", 4)
    esp.wait_state(seqready=1, seqlen=4)
    esp.page("TOGGLE")  # Pad 1 on step 1
    esp.wait_state(seqready=1, seqpads=1)
    esp.softkey("Play")
    esp.wait_state(seqplaying=1)
    time.sleep(0.7)
    assert daisy.state()["voices"] == "1"
    esp.page("PAD", 16)
    esp.page("TOGGLE")  # adds Pad 16 to the step
    esp.wait_state(seqready=1, seqpads=1 | (1 << 15))
    daisy.wait_state(voices=lambda n: int(n) >= 2)
    esp.page("TOGGLE")  # removes it again
    esp.wait_state(seqready=1, seqpads=1)
    daisy.wait_state(voices=1)
    esp.softkey("Stop")
    esp.wait_state(seqplaying=0)
    esp.home()
