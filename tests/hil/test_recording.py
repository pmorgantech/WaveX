"""Both recording source families share one acknowledged take workflow."""

import time

import pytest
from test_key_map import map_action
from wavex_target import GM_PAD_FIRST_NOTE


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.parametrize("source", [0, 3])
def test_capture_audition_save_and_assign(at_perform, daisy, source):
    esp = at_perform
    esp.track(15)
    esp.open_mode("Sample", "Record")
    initial = esp.wait_state(recready="1")
    if initial["recstate"] == "4":
        esp.softkey("Done" if initial["recsaved"] == "1" else "Discard")
    esp.wait_state(recready="1", recstate="0")
    esp.page("SOURCE", source)
    esp.page("NAME", f"HIL take {time.time_ns()} {source}")
    esp.softkey("Arm")
    esp.wait_state(recready="1", recstate="1")
    esp.softkey("Start")
    esp.wait_state(
        recready="1",
        recstate="2",
        recframes=lambda n: int(n) >= 4800,
    )
    esp.softkey("Stop")
    take = esp.wait_state(
        recready="1",
        recstate="4",
        recsample=lambda n: int(n) > 0,
    )
    assert take["recerror"] == "0", take
    sample = int(take["recsample"])
    esp.softkey("Audition")
    time.sleep(0.15)
    esp.wait_state(recready="1", recstate="4", recerror="0", sk1en="1")
    esp.softkey("Stop")
    time.sleep(0.15)
    esp.wait_state(recready="1", recstate="4", sk4en="1")
    esp.softkey("Save")
    time.sleep(0.2)
    saved = esp.wait_state(timeout=45, recready="1", recstate="4")
    assert saved["recsaved"] == "1", saved
    assert saved["recerror"] == "0", saved
    assert int(saved["recsample"]) == sample
    esp.key("SHIFT")
    esp.softkey("To keys" if source == 3 else "To pad")
    prefix = "key" if source == 3 else "kit"
    # To pad / To keys opens the Map editor for the take. With no cursor
    # Voice it reads nothing yet (`*ready` stays 0): Actions > New creates it.
    esp.wait_state(assigntake=sample)
    map_action(esp, "New keys" if source == 3 else "New kit")
    # The tap lands asynchronously; wait for the confirm view (3) the way
    # test_key_map / test_kit_sequence do before pressing its Confirm.
    esp.wait_state(**{prefix + "view": "3"})
    esp.softkey("Confirm")
    esp.wait_state(**{prefix + "view": "1"})
    esp.page("NAME", "HIL recorded assignment")
    esp.softkey("Confirm")
    esp.wait_state(**{prefix + "ready": "1", prefix + "editable": "1"})
    esp.softkey("Assign sample")
    esp.wait_state(**{prefix + "ready": "1", prefix + "sample": sample})
    # Keys bind the sample at middle C; a kit binds it to pad 1.
    note = 60 if source == 3 else GM_PAD_FIRST_NOTE
    daisy.note(15, note, 100, True)
    daisy.note(15, note, 0, False)
    esp.perform()
    daisy.unbind_track(15)
    daisy.unload_sample(sample)
