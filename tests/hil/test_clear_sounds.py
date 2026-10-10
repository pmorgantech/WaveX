"""HV-050 step m: Clear all sounds (voice/Preset roadmap Stage 8a).

PROJECT_CLEAR_SOUNDS empties the Voice Pool and the Preset Pool and
unbinds every Track; samples stay loaded. The Daisy owns the unsaved-sounds
question and refuses an unconfirmed clear of unsaved sounds. The UI side is
Preset -> Banks, Shift -> Clear all.... Written against the host-tested
page; first run on the bench is the acceptance.
"""

import time

import pytest
from wavex_target import reset_sounds

PROJECT_UNSAVED = 12
PROJECT_CLEAR_SOUNDS = 5


@pytest.fixture(name="clean")
def clean(esp32, daisy):
    reset_sounds(esp32, daisy)
    yield
    reset_sounds(esp32, daisy)
    esp32.perform()


def _sounds(daisy, sample_path):
    """One loaded sample bound to Track 1: a Quick Voice and its Preset.

    The sounds then differ from the last save, so the Daisy reports them
    as unsaved. Returns the sample's Pool id.
    """
    before = set(daisy.samples())
    daisy.load_sample(2000, sample_path)
    deadline = time.monotonic() + 30
    while not (added := set(daisy.samples()) - before):
        assert time.monotonic() < deadline, f"no load: {sample_path}"
        time.sleep(0.1)
    sample = added.pop()
    daisy.bind_track(0, sample)
    deadline = time.monotonic() + 10
    while daisy.tracks()[0] == "empty":
        assert time.monotonic() < deadline, "Track 1 did not bind"
        time.sleep(0.1)
    return sample


def _banks(esp):
    esp.open_mode("Preset", "Banks")
    return esp.wait_state(bankready=1)


def _ask(esp):
    """Shift -> Clear all...; waits for the dialog to have its answers."""
    _banks(esp)
    esp.key("SHIFT")
    esp.softkey("Clear all...", esp.wait_state(shift="1"))
    return esp.wait_state(bankclear=2)


def _project_page(esp):
    esp.open_mode("System", "Projects")
    return esp.wait_state(projectready=1)


def _pool_count(esp):
    esp.open_mode("Voice", "Voices")
    voices = int(esp.wait_state(poolready=1)["poolcount"])
    esp.open_mode("Preset", "Presets")
    presets = int(esp.wait_state(presetready=1)["presetcount"])
    return voices, presets


@pytest.mark.both
@pytest.mark.sdcard
def test_clear_refuses_unsaved_sounds_without_the_flag(
    esp32, daisy, clean, sample_path
):
    _sounds(daisy, sample_path)
    st = _project_page(esp32)
    assert int(st["projectdirty"]) & 1  # sounds differ from the last save
    daisy.clear_all_sounds(discard=False)
    st = esp32.wait_state(
        projecterror=PROJECT_UNSAVED,
        projectop=PROJECT_CLEAR_SOUNDS,
    )
    assert st["projectbusy"] == "0"
    # Nothing changed: the sounds and the Track binding are still there.
    voices, presets = _pool_count(esp32)
    assert voices >= 1 and presets >= 1
    assert daisy.tracks()[0] != "empty"
    assert daisy.samples()


@pytest.mark.both
@pytest.mark.sdcard
def test_dialog_cancel_leaves_everything(esp32, daisy, clean, sample_path):
    _sounds(daisy, sample_path)
    before = _pool_count(esp32)
    st = _ask(esp32)
    assert "Voice" in st["bankwill"] and "Track_1" in st["bankwill"]
    keys = esp32.softkeys(st)
    # Unsaved sounds: Save as Bank / Clear / Cancel.
    assert {"Cancel", "Save as Bank...", "Clear"} <= set(keys)
    esp32.softkey("Cancel", st)
    esp32.wait_state(bankclear=0)
    assert _pool_count(esp32) == before
    assert daisy.tracks()[0] != "empty"


@pytest.mark.both
@pytest.mark.sdcard
def test_dialog_clear_empties_both_pools_and_unbinds_tracks(
    esp32, daisy, clean, sample_path
):
    sample = _sounds(daisy, sample_path)
    st = _ask(esp32)
    esp32.softkey("Clear", st)
    st = esp32.wait_state(bankclear=0, bankpending=0, timeout=15)
    assert st["bankmsg"].startswith("Cleared_")
    assert _pool_count(esp32) == (0, 0)
    assert all(state == "empty" for state in daisy.tracks().values())
    # Unload stays explicit: the sample is still resident, now unowned.
    assert sample in daisy.samples()
    # The sounds are not saved (they differ from the last save), so a
    # second ask still offers Save as Bank; with nothing left it offers no
    # Clear.
    st = _ask(esp32)
    assert not esp32.softkeys(st)["Clear"][1]
    esp32.softkey("Cancel", st)


@pytest.mark.both
def test_clear_all_sounds_op_is_idempotent_and_confirmed(
    esp32, daisy, clean, sample_path
):
    _sounds(daisy, sample_path)
    daisy.clear_all_sounds(discard=True)
    assert esp32.pools_empty(timeout=10)
    # A second confirmed clear of the empty set changes nothing and fails
    # nowhere.
    daisy.clear_all_sounds(discard=True)
    st = _project_page(esp32)
    assert st["projecterror"] in ("0", str(PROJECT_UNSAVED))
    assert esp32.pools_empty(timeout=10)
