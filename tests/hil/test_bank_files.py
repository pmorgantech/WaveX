"""HV-016: real Bank UI/SD transactions and Bank import into the Pool.

Replaces the live bench session, creates uniquely named Bank copies, and leaves
those files for inspection. Source WAVs and existing saved files are preserved.
BANKSTATS measures foreground service wall time, not callback cycles or MIDI
wire jitter; this small workload cannot close the full performance gate.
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

BANK_IMPORT_ADD = 11


def _grid(esp):
    esp.open_menu("Project")
    esp.wait_state(trackready=1)
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Banks")
    esp.wait_state(page="Banks", bankready=1)
    if esp.state()["shift"] == "1":
        esp.key("SHIFT")
    esp.wait_state(shift=0)


def _banks(esp):
    # Banks (import grid) opens first; the file and slot tools are behind
    # Shift > Slot tools.
    _grid(esp)
    esp.key("SHIFT")
    esp.wait_state(shift=1)
    esp.softkey("Slot tools")
    esp.wait_state(page="Bank_Manager", bankready=1)
    if esp.state()["shift"] == "1":
        esp.key("SHIFT")
    esp.wait_state(shift=0)


def _files(esp, enabled):
    if esp.state()["shift"] != str(int(enabled)):
        esp.key("SHIFT")
    esp.wait_state(shift=int(enabled))


def _select(esp, slot, timeout=10.0):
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
    esp.wait_state(bankselected=1)


def _add(esp, daisy, slot, record_property):
    """Banks grid: Add selected imports one Bank slot as a new Pool sound."""
    _grid(esp)
    _select(esp, slot)
    label = "Add selected"
    stats = _operation(esp, daisy, label, BANK_IMPORT_ADD, record_property)
    esp.wait_state(bankselected=0)
    return stats


def _operation(esp, daisy, label, op, record_property, confirm=False):
    _files(esp, label in ("New", "Open", "Save copy", "Clear copy"))
    # SD service can exceed the ordinary 3-second console timeout. Keep one
    # query outstanding until the job deadline: premature fixture cleanup
    # otherwise sends Stop into the held line reader and increments dropped.
    previous = daisy.cmd("BANKSTATS", timeout=60)["request"]
    start = time.monotonic()
    esp.softkey(label)
    if label == "Open":
        esp.wait_state(page="Bank_Files")
        esp.softkey("Open name")
    if confirm:
        esp.wait_state(bankconfirm=op)
        esp.softkey("Confirm")
    deadline = start + 60
    while True:
        remaining = max(0.1, deadline - time.monotonic())
        stats = daisy.cmd("BANKSTATS", timeout=remaining)
        if stats["request"] != previous and stats["busy"] == "0":
            break
        assert time.monotonic() < deadline, (label, stats, esp.state())
        time.sleep(0.1)
    assert stats["op"] == str(op) and stats["error"] == "0", stats
    assert int(stats["pumps"]) > 0 and int(stats["max_us"]) > 0, stats
    esp.wait_state(bankready=1, bankpending=0, bankconfirm=0, bankerror=0)
    # Distinct request IDs let repeated import/copy measurements coexist.
    key = f"bank_{op}_{stats['request']}"
    record_property(key, repr(stats))
    elapsed_ms = round((time.monotonic() - start) * 1000)
    record_property(key + "_ui_wall_ms", elapsed_ms)
    return stats


@pytest.mark.both
@pytest.mark.sdcard
@pytest.mark.usefixtures("empty_project")
def test_bank_copy_import_failure_isolation_and_service_timing(
    esp32, daisy, sequence_samples, record_property
):
    esp = esp32
    sample, second = sequence_samples
    daisy.bind_track(0, sample)
    daisy.bind_track(1, sample)
    state = daisy.cmd("LFO", 0, 0)
    values = (4, 8, 0, 1, 0.01, 0.125, 0.75)
    _lfo(daisy, 891001, int(state["revision"]), 0, values)
    _track(esp, 1, trackloaded=1)
    for field, value, readback in (
        ("MIDI", 3, "midiin"),
        ("LEVEL", 3900, "mixgain"),
        ("PAN", 12000, "mixpan"),
    ):
        esp.page(field, value)
        esp.wait_state(trackready=1, mixready=1, **{readback: value})
    other_track = daisy.tracks()[1]
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    underruns = int(daisy.state()["underruns"])
    prefix = "HILB " + str(time.time_ns())[-15:]
    base, stored, copied, cleared = (prefix + suffix for suffix in "ABCD")

    _banks(esp)
    _files(esp, True)
    esp.page("NAME", base)
    _operation(esp, daisy, "New", 1, record_property)
    _files(esp, False)
    esp.wait_state(bankslot=1, bankoccupied=0)
    esp.softkey("Previous")
    esp.wait_state(bankready=1, bankslot=128, bankoccupied=0)
    esp.page("NAME", stored)
    _operation(esp, daisy, "Store copy", 4, record_property, confirm=True)
    esp.wait_state(bankoccupied=1, bankname=stored.replace(" ", "_"))
    assert daisy.state()["voices"] == "1"

    # Add selected is additive: the stored copy becomes a new Pool sound and
    # the edited working sound, both Tracks and the sounding voice are kept.
    state = daisy.cmd("LFO", 0, 0)
    values = (0, 0, 1, 0, 100.0, 0.0, 0.0)
    _lfo(daisy, 891002, int(state["revision"]), 0, values)
    edited = daisy.cmd("LFO", 0, 0)
    before_tracks = daisy.tracks()
    _add(esp, daisy, 128, record_property)
    assert daisy.cmd("LFO", 0, 0) == edited
    assert daisy.tracks() == before_tracks
    assert daisy.state()["voices"] == "1"
    _track(esp, 1, trackloaded=1, midiin=3, mixgain=3900, mixpan=12000)

    _banks(esp)
    esp.softkey("Previous")
    esp.wait_state(bankready=1, bankslot=128, bankoccupied=1)
    _files(esp, True)
    esp.page("NAME", copied)
    _operation(esp, daisy, "Save copy", 3, record_property)
    esp.page("NAME", cleared)
    _operation(esp, daisy, "Clear copy", 5, record_property, confirm=True)
    esp.wait_state(bankoccupied=0)
    esp.page("NAME", stored)
    _operation(esp, daisy, "Open", 2, record_property)
    esp.wait_state(bankoccupied=1)
    # Existing destinations and missing sources must retain the active Bank.
    _files(esp, True)
    esp.softkey("Save copy")
    esp.wait_state(bankready=1, bankerror=4)
    esp.page("NAME", "Missing " + str(time.time_ns())[-14:])
    _files(esp, True)
    esp.softkey("Open")
    esp.wait_state(bankready=1, bankerror=3, bankname=stored.replace(" ", "_"))
    assert daisy.tracks()[1] == other_track
    # A repeat import is another new Pool sound; its shared PCM deduplicates.
    # (Imported sounds own their samples, so a cold-PCM admission cannot be
    # staged here until the Pool can delete sounds; unit tests cover it.)
    before_tracks = daisy.tracks()
    before_samples = set(daisy.samples())
    _add(esp, daisy, 128, record_property)
    assert set(daisy.samples()) == before_samples
    assert daisy.tracks() == before_tracks
    assert daisy.state()["voices"] == "1"
    assert int(daisy.state()["underruns"]) == underruns
    # Add a second occupied slot for the copy/move checks below.
    daisy.note(1, 60, on=False)
    daisy.bind_track(0, second)
    _banks(esp)
    esp.softkey("Next")
    esp.wait_state(bankready=1, bankslot=1, bankoccupied=0)
    esp.page("NAME", prefix + "E")
    _operation(esp, daisy, "Store copy", 4, record_property, confirm=True)
    daisy.note(1, 60)
    daisy.wait_state(voices=1)
    # Program Change now selects resident Preset slots (no Bank job); its HIL
    # coverage needs a Preset-slot console readback (roadmap backlog).
    assert int(daisy.state()["underruns"]) == underruns
    # Copy slot 128 into empty slot 2; move that copy over occupied slot 1.
    before_tracks = daisy.tracks()
    revisions = [daisy.cmd("EDIT", t)["revision"] for t in range(3)]
    before_samples = set(daisy.samples())
    _banks(esp)
    esp.softkey("Previous")
    esp.wait_state(bankready=1, bankslot=128, bankoccupied=1)
    _files(esp, True)
    esp.softkey("Slot tools")
    esp.wait_state(banktools=1, banksource=128, shift=0)
    for slot in (1, 2):
        esp.softkey("Next")
        esp.wait_state(bankready=1, bankslot=slot, banksource=128)
    esp.wait_state(bankoccupied=0)
    esp.page("NAME", prefix + "F")
    _operation(esp, daisy, "Copy here", 9, record_property, confirm=True)
    esp.wait_state(bankoccupied=1, banksource=0)
    esp.softkey("Source")
    esp.wait_state(banksource=2)
    esp.softkey("Previous")
    esp.wait_state(bankready=1, bankslot=1, bankoccupied=1, banksource=2)
    esp.page("NAME", prefix + "G")
    previous = daisy.cmd("BANKSTATS", timeout=60)["request"]
    esp.softkey("Move here")
    esp.wait_state(bankconfirm=10)
    esp.softkey("Cancel")
    esp.wait_state(bankconfirm=0, bankready=1, banksource=2)
    assert daisy.cmd("BANKSTATS", timeout=60)["request"] == previous
    _operation(esp, daisy, "Move here", 10, record_property, confirm=True)
    esp.wait_state(bankoccupied=1, banksource=0)
    assert daisy.tracks() == before_tracks
    assert [daisy.cmd("EDIT", t)["revision"] for t in range(3)] == revisions
    assert set(daisy.samples()) == before_samples
    assert daisy.state()["voices"] == "1"
    esp.softkey("Next")
    esp.wait_state(bankready=1, bankslot=2, bankoccupied=0)
    esp.softkey("Back")  # leave Slot tools, keeping destination selection
    esp.wait_state(banktools=0)
    esp.page("NAME", prefix + "F")
    _operation(esp, daisy, "Open", 2, record_property)
    esp.wait_state(bankslot=2, bankoccupied=1)
    esp.page("NAME", prefix + "E")
    _operation(esp, daisy, "Open", 2, record_property)
    esp.wait_state(bankslot=2, bankoccupied=0)
    esp.page("NAME", prefix + "G")
    _operation(esp, daisy, "Open", 2, record_property)
    esp.softkey("Back")  # Bank Manager -> Banks grid, now showing Bank G
    esp.wait_state(page="Banks", bankready=1)
    before_tracks = daisy.tracks()
    _add(esp, daisy, 1, record_property)
    assert daisy.tracks() == before_tracks
    assert daisy.state()["voices"] == "1"
    assert int(daisy.state()["underruns"]) == underruns
    daisy.note(1, 60, on=False)
    esp.home()
