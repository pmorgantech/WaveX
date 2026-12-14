"""HV-016 / HV-050h: Bank 4.0 save and import through the real UI/SD path.

A Bank stores the whole Voice Pool and Preset Pool, or a selected subset of
Presets with the Voices they name (voice/Preset roadmap Stage 7c). These
cases replace the bench session, create uniquely named Bank
files and leave them for inspection. Source WAVs and existing saved files are
preserved. BANKSTATS measures foreground service wall time, not callback
cycles or MIDI wire jitter; this small workload cannot close the full
performance gate. They are written against the host-tested pages and have not
been run on hardware.
"""

import time

import pytest
from test_instrument_lfos import _lfo
from test_project_files import empty_project  # noqa: F401
from test_project_files import _track
from test_sequencer_tracks import (  # noqa: F401
    sequence_samples as sequence_samples_fixture,
)
from wavex_target import TargetError

BANK_NEW = 1
BANK_OPEN = 2
BANK_SAVE_COPY = 3
BANK_IMPORT_ADD = 11
BANK_IMPORT_REPLACE = 12
BANK_IMPORT_ALL = 13
BANK_EXPORT = 14

BANK_EXISTS = 4
BANK_NOT_FOUND = 3


def _shift(esp, enabled):
    if esp.state()["shift"] != str(int(enabled)):
        esp.key("SHIFT")
    esp.wait_state(shift=int(enabled))


def _grid(esp):
    """Preset > Banks: the Preset grid of the open Bank."""
    esp.open_mode("Preset", "Banks")
    esp.wait_state(bankready=1)


def _select(esp, slot, count=1, timeout=10.0):
    """Select one occupied grid slot once its listing has been read."""
    deadline = time.monotonic() + timeout
    while True:
        try:
            esp.page("SELECT", slot)
            break
        except TargetError:
            if time.monotonic() >= deadline:
                raise
        time.sleep(0.1)
    esp.wait_state(bankselected=count)


def _sheet(esp, name):
    """Fill the open name sheet and confirm it."""
    esp.page_retry("NAME", name)
    esp.softkey("Confirm")


def _operation(esp, daisy, press, op, record_property):
    """Run `press` and wait for the Bank job it starts to finish.

    SD service can exceed the ordinary 3-second console timeout. Keep one
    query outstanding until the job deadline: premature fixture cleanup
    otherwise sends Stop into the held line reader and increments dropped.
    """
    previous = daisy.cmd("BANKSTATS", timeout=60)["request"]
    start = time.monotonic()
    press()
    deadline = start + 60
    while True:
        remaining = max(0.1, deadline - time.monotonic())
        stats = daisy.cmd("BANKSTATS", timeout=remaining)
        if stats["request"] != previous and stats["busy"] == "0":
            break
        assert time.monotonic() < deadline, (op, stats, esp.state())
        time.sleep(0.1)
    assert stats["op"] == str(op) and stats["error"] == "0", stats
    assert int(stats["pumps"]) > 0 and int(stats["max_us"]) > 0, stats
    esp.wait_state(bankready=1, bankpending=0, bankconfirm=0, bankerror=0)
    # Distinct request IDs let repeated import/copy measurements coexist.
    key = f"bank_{op}_{stats['request']}"
    record_property(key, repr(stats))
    wall_ms = round((time.monotonic() - start) * 1000)
    record_property(key + "_ui_wall_ms", wall_ms)
    return stats


def _new_bank(esp, daisy, name, record_property):
    def press():
        _shift(esp, False)
        esp.softkey("New...")
        _sheet(esp, name)

    return _operation(esp, daisy, press, BANK_NEW, record_property)


def _save_as_bank(esp, daisy, name, record_property):
    def press():
        _shift(esp, False)
        esp.softkey("Save as Bank...")
        _sheet(esp, name)

    return _operation(esp, daisy, press, BANK_EXPORT, record_property)


def _open_bank(esp, daisy, name, record_property):
    def press():
        esp.page("OPEN", name)

    return _operation(esp, daisy, press, BANK_OPEN, record_property)


def _add(esp, daisy, slots, record_property):
    """Add selected: each chosen Bank Preset lands in a free Preset slot."""
    _grid(esp)  # the page that names the Tracks may have been left since
    for slot in slots:
        _select(esp, slot, count=slots.index(slot) + 1)

    def press():
        _shift(esp, False)
        esp.softkey("Add selected")

    stats = _operation(esp, daisy, press, BANK_IMPORT_ADD, record_property)
    esp.wait_state(bankselected=0)
    return stats


def _as_loaded(tracks):
    """A Track bound straight from a Sample reads sample:<id> until its
    Preset is read back from a Bank, then instrument:<name> (the Quick
    Voice's own name): compare both spellings as the same binding."""
    quick = "instrument:Quick_Voice"
    return {
        track: quick if state.startswith("sample:") else state
        for track, state in tracks.items()
    }


def _tracks_stay(daisy, before):
    assert _as_loaded(daisy.tracks()) == _as_loaded(before)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.usefixtures("empty_project")
def test_bank_save_import_copy_and_failure_isolation(
    esp32, daisy, sequence_samples, record_property
):
    esp = esp32
    sample, second = sequence_samples
    daisy.bind_track(0, sample)
    daisy.bind_track(1, sample)
    state = daisy.cmd("LFO", 0, 0)
    values = (4, 8, 0, 1, 0.01, 0.125, 0.75)
    _lfo(daisy, daisy.next_request(), int(state["revision"]), 0, values)
    _track(esp, 1, trackloaded=1)
    esp.page_retry("MIDI", 3)
    esp.wait_state(trackready=1, midiin=3)
    esp.open_mode("Play", "Mixer")
    esp.page("SELECT", 1)
    for field, value, readback in (
        ("LEVEL", 3900, "mixgain"),
        ("PAN", 12000, "mixpan"),
    ):
        esp.page_retry(field, value)
        esp.wait_state(mixready=1, **{readback: value})
    other_track = daisy.tracks()[1]
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    underruns = int(daisy.state()["underruns"])
    prefix = "HILB " + str(time.time_ns())[-15:]
    base, saved, copied = (prefix + suffix for suffix in "ABC")

    # New: an empty Bank opens with no Presets and no Voices.
    _grid(esp)
    _new_bank(esp, daisy, base, record_property)
    esp.wait_state(bankname=base.replace(" ", "_"), bankpresets=0)

    # Save as Bank writes the whole set, every Preset and every Voice, then
    # opens the new Bank. The two Tracks' Presets are the only ones.
    _save_as_bank(esp, daisy, saved, record_property)
    esp.wait_state(
        bankname=saved.replace(" ", "_"),
        bankpresets=2,
        bankvoices=lambda v: int(v) >= 1,
    )
    assert daisy.state()["voices"] == "1"

    # Add selected is additive: the saved Preset becomes a new Preset in the
    # first free slot with its own copy of the Voice. The working Presets, both
    # Tracks and the sounding voice are kept; the result lists the move.
    before_tracks = daisy.tracks()
    _add(esp, daisy, [1], record_property)
    esp.wait_state(bankmsg=lambda m: m.startswith("1_Preset_added"))
    esp.wait_state(bankmsg=lambda m: "Moved" in m and "1>3" in m)
    _tracks_stay(daisy, before_tracks)
    assert daisy.state()["voices"] == "1"
    _track(esp, 1, trackloaded=1, midiin=3, mixgain=3900, mixpan=12000)
    # A repeat Add copies the Voice again and shares the PCM.
    before_samples = set(daisy.samples())
    _add(esp, daisy, [1], record_property)
    assert set(daisy.samples()) == before_samples
    _tracks_stay(daisy, before_tracks)
    assert int(daisy.state()["underruns"]) == underruns

    # Replace selected names the Track that plays the Preset, then keeps that
    # Track on the same Preset slot number.
    _select(esp, 2)
    esp.softkey("Replace...")
    esp.wait_state(bankconfirm=1, bankwill=lambda w: "T2_" in w)
    esp.softkey("Cancel")
    esp.wait_state(bankconfirm=0, bankready=1)

    def replace():
        esp.softkey("Replace...")
        esp.wait_state(bankconfirm=1)
        esp.softkey("Replace")

    _operation(esp, daisy, replace, BANK_IMPORT_REPLACE, record_property)
    _tracks_stay(daisy, before_tracks)
    assert _as_loaded(daisy.tracks())[1] == _as_loaded({1: other_track})[1]
    esp.wait_state(bankselected=lambda v: int(v) >= 0)

    # Save copy duplicates the open Bank under a new name.
    def copy():
        _shift(esp, True)
        esp.softkey("Save copy...")
        _sheet(esp, copied)
        esp.wait_state(bankconfirm=3)
        esp.softkey("Save copy")

    _operation(esp, daisy, copy, BANK_SAVE_COPY, record_property)
    esp.wait_state(bankname=copied.replace(" ", "_"), bankpresets=2)

    # Existing destinations and missing sources keep the active Bank.
    _shift(esp, True)
    esp.softkey("Save copy...")
    _sheet(esp, copied)
    esp.wait_state(bankconfirm=3)
    esp.softkey("Save copy")
    esp.wait_state(bankready=1, bankerror=BANK_EXISTS)
    esp.page("OPEN", "Missing " + str(time.time_ns())[-14:])
    esp.wait_state(
        bankready=1,
        bankerror=BANK_NOT_FOUND,
        bankname=copied.replace(" ", "_"),
    )
    assert _as_loaded(daisy.tracks())[1] == _as_loaded({1: other_track})[1]
    assert int(daisy.state()["underruns"]) == underruns
    daisy.note(1, 60, on=False)
    esp.perform()


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.usefixtures("empty_project")
def test_bank_replace_complete_set_keeps_track_preset_numbers(
    esp32, daisy, sequence_samples, record_property
):
    esp = esp32
    sample, second = sequence_samples
    daisy.bind_track(0, sample)
    daisy.bind_track(1, second)
    before_tracks = daisy.tracks()
    underruns = int(daisy.state()["underruns"])
    name = "HILB " + str(time.time_ns())[-15:] + " S"

    _grid(esp)
    _save_as_bank(esp, daisy, name, record_property)
    esp.wait_state(bankpresets=2)

    def replace_all():
        _shift(esp, True)
        esp.softkey("Replace all...")
        esp.wait_state(bankconfirm=2)
        esp.softkey("Replace all")

    _operation(esp, daisy, replace_all, BANK_IMPORT_ALL, record_property)
    # Both pools are the Bank; each Track is on the same Preset slot.
    _tracks_stay(daisy, before_tracks)
    assert int(daisy.state()["underruns"]) == underruns
    esp.perform()


def _presets(esp):
    """Preset > Presets: the Preset Pool grid."""
    esp.open_mode("Preset", "Presets")
    esp.wait_state(presetready=1)


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.usefixtures("empty_project")
def test_presets_export_selected_and_the_whole_set(
    esp32, daisy, sequence_samples, record_property
):
    """Save as Bank: marked Presets only, or the whole set."""
    esp = esp32
    sample, second = sequence_samples
    daisy.bind_track(0, sample)
    daisy.bind_track(1, second)
    prefix = "HILB " + str(time.time_ns())[-15:]
    subset, whole = prefix + " S", prefix + " W"

    def saved(count):
        esp.wait_state(
            timeout=60,
            presetbankbusy=0,
            presetmsg=lambda m: m.startswith(f"Saved_{count}_Preset"),
        )

    # Export selected: mark one Preset, then save it with its Voices.
    _presets(esp)
    _shift(esp, False)
    esp.softkey("Save as Bank...")
    esp.wait_state(presetmode=3, presetmarked=0)
    esp.page("MARK", 1)
    esp.wait_state(presetmarked=1)
    esp.softkey("Export marked...")
    _sheet(esp, subset)
    saved(1)

    # Whole set: every Preset and every Voice, referenced or not.
    _shift(esp, False)
    esp.softkey("Save as Bank...")
    esp.wait_state(presetmode=3)
    esp.softkey("Whole set...")
    _sheet(esp, whole)
    saved(2)

    # The Banks grid shows each file as the Bank it is.
    _grid(esp)
    _open_bank(esp, daisy, subset, record_property)
    esp.wait_state(bankname=subset.replace(" ", "_"), bankpresets=1)
    _open_bank(esp, daisy, whole, record_property)
    esp.wait_state(bankname=whole.replace(" ", "_"), bankpresets=2)
    esp.perform()
