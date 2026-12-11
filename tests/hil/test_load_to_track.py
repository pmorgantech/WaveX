"""Memory-only import and the explicit Load & Play shortcut.

Needs a card with the WAVs `--hil-sample` / `--hil-sample2` point at
(defaults: /Drums/Kicks/bassdr01.wav and bassdr02.wav).
The sixteen-sample case requires sixteen PCM16 WAVs in /Drums/Kicks.
Override the default fixture paths if those assets/sidecars are invalid.
Failure injection needs an existing invalid WAV via --hil-invalid-sample.
"""

import os
import time
from pathlib import Path

import pytest
from wavex_target import reset_sounds

MSG_SAMPLE_LOAD = 0x04


@pytest.fixture(autouse=True)
def leave_the_daisy_clean(daisy, at_perform):
    """Each test claims Tracks and loads samples; give them back after."""
    reset_sounds(at_perform, daisy)
    yield
    reset_sounds(at_perform, daisy)


def _split(path):
    d, f = os.path.split(path)
    return (d or "/"), f


def _open_browser(esp, path, slot=128):
    """Sample > Samples (Card view), listing `path`'s directory.

    A Voice file (.sfz / .wxv) opens Voice > Voices > Import... > From
    file... on the empty Voice Pool slot `slot` instead; its Import key
    reads "Import to slot <slot>".
    """
    voice_file = path.lower().endswith((".sfz", ".wxv"))
    if voice_file:
        esp.open_voice_browser(slot)
    else:
        esp.open_mode("Sample", "Samples")
        esp.page("VIEW", "Card")
        esp.wait_state(samples="Card")
    d, f = _split(path)
    # Opening Browse already starts a listing. Let that transaction settle
    # before changing directories: browse replies have no request ID.
    time.sleep(1.0)
    # Refreshing the same directory intentionally preserves its window.
    # Visit the parent first to reset the remembered late-page highlight.
    if d != "/" and esp.state().get("dir") == d.replace(" ", "_"):
        parent = os.path.dirname(d) or "/"
        esp.page("DIR", parent)
        esp.wait_state(
            dir=parent.replace(" ", "_"),
            entries=lambda n: int(n) > 0,
        )
        time.sleep(0.5)
    esp.page("DIR", d)
    # STATE reports text with spaces as underscores (one flat line).
    # A directory may hold a single file; the listing has no ".." row.
    esp.wait_state(
        timeout=8.0,
        dir=d.replace(" ", "_"),
        entries=lambda n: int(n) > 0,
    )
    # A multi-packet listing can have entries before this filename arrives.
    # Retry selection, never the directory request (which would overlap reads).
    esp.select_file(f, timeout=8.0)
    import_key = {"sk2": f"Import_to_slot_{slot}"}
    return esp.wait_state(
        sel=f.replace(" ", "_"),
        **(import_key if voice_file else {"sk3": "Load"}),
    )


def _free_track(daisy, avoid=()):
    for t, state in sorted(daisy.tracks().items()):
        if state == "empty" and t not in avoid:
            return t
    pytest.skip("no empty Track on the Daisy")


def _wait_picker(esp):
    """The picker flag flips at once; its softkeys and prompt land on the
    next UI pass (the browser defers widget work), so wait for all three."""
    return esp.wait_state(
        picker="1",
        sk0="Cancel",
        status=lambda s: "replace" in s or "onto_Track" in s,
    )


def _load_and_wait(esp, timeout=25.0, expected_failure=False):
    """Import a WAV into the Pool; this helper never assigns a Track."""
    previous = esp.state().get("importresult", "0")
    esp.softkey("Load")
    state = esp.wait_state(
        timeout=timeout,
        status=lambda s: "Imported_to_Sample_Pool" in s or "Load_failed" in s,
        sk3="Load",
        sk3en="1",
        importresult=lambda n: n != previous and int(n) > 0,
    )
    if expected_failure:
        assert "Load_failed" in state["status"], state
    else:
        assert "Imported_to_Sample_Pool" in state["status"], state
    return state


def _shift_softkey(esp, label):
    """Taps `label` on the Shift row, leaving Shift off afterwards."""
    if esp.state()["shift"] != "1":
        esp.key("SHIFT")
        esp.wait_state(shift=1)
    # The shifted row is rebuilt a UI pass after the key lands.
    deadline = time.monotonic() + 5.0
    while label not in esp.softkeys():
        if time.monotonic() > deadline:
            break
        time.sleep(0.1)
    esp.softkey(label)
    # A tap on the Shift row drops Shift by itself; only toggle it if it held.
    time.sleep(0.5)
    if esp.state()["shift"] == "1":
        esp.key("SHIFT")
    esp.wait_state(shift=0)


def _focus_sample(esp, sample_id, minimum_total=1):
    """Sample > Samples (Memory view), focusing `sample_id`'s row."""
    esp.open_mode("Sample", "Samples")
    esp.page("VIEW", "Memory")
    state = esp.wait_state(
        samples="Memory",
        rows=lambda n: int(n) > 0,
        total=lambda n: int(n) >= minimum_total,
    )
    total = int(state["total"])
    for _ in range(total):
        state = esp.state()
        if int(state["focusid"]) == sample_id:
            return state
        prev = state["focusid"]
        _shift_softkey(esp, "Next")
        state = esp.wait_state(focusid=lambda n: int(n) > 0 and n != prev)
        if int(state["focusid"]) == sample_id:
            return state
    raise AssertionError(f"Sample {sample_id} not found in Pool")


@pytest.mark.both
@pytest.mark.sdcard
def test_later_browse_pages_preserve_an_early_sample_selection(esp32, daisy):
    esp = esp32
    track = _free_track(daisy)
    esp.track(track)
    _open_browser(esp, "/Drums/Kicks/bassdr01.wav")
    time.sleep(1.0)
    final_count = int(esp.state()["entries"])
    esp.page("DIR", "/")
    esp.wait_state(dir="/", entries=lambda n: int(n) > 0)
    time.sleep(1.0)
    # This regression uses the bench's paginated directory. The test must
    # actually select before the last page, otherwise it proves nothing.
    log_offset = Path(esp.logfile).stat().st_size
    esp.page("DIR", "/Drums/Kicks")
    first = esp.wait_state(entries=lambda n: int(n) >= 20, timeout=10)
    if int(first["entries"]) >= final_count:
        pytest.skip("all pages arrived before the early-selection window")
    esp.page("SEL", "bassdr01.wav")
    settled = esp.wait_state(
        entries=final_count,
        sel="bassdr01.wav",
        timeout=10,
    )
    # STATE polling can miss the early-selection window. The UI's ordered
    # event log establishes that selection preceded the final page instead.
    with open(esp.logfile, "rb") as capture:
        capture.seek(log_offset)
        events = capture.read().decode(errors="replace")
    selection = f"File selected by index {settled['selidx']}: bassdr01.wav"
    selected = events.find(selection)
    last_page = f"Pagination complete: loaded {final_count} entries"
    completed = events.find(last_page)
    if selected < 0 or completed < 0 or selected >= completed:
        pytest.skip("selection before the final page was not captured")
    # One more UI pass catches a deferred metadata update restoring index 0.
    assert esp.state()["sel"] == "bassdr01.wav"
    loaded = _load_and_wait(esp)
    assert loaded["status"].startswith("Imported_to_Sample_Pool"), loaded
    assert int(loaded["lastid"]) in daisy.samples()
    assert daisy.tracks()[track] == "empty"


@pytest.mark.both
@pytest.mark.sdcard
def test_import_preserves_all_tracks_and_routing(esp32, daisy, sample_path):
    esp32.track(_free_track(daisy))
    before, routing = daisy.tracks(), daisy.routing()
    _open_browser(esp32, sample_path)
    state = _load_and_wait(esp32)
    sample_id = int(state["lastid"])
    assert sample_id > 0
    assert sample_id in daisy.samples()
    assert daisy.tracks() == before
    assert daisy.routing() == routing
    _focus_sample(esp32, sample_id)
    assert esp32.state()["focuspinned"] == "1"


@pytest.mark.both
@pytest.mark.sdcard
def test_import_preserves_occupied_track_and_collects_samples(
    esp32, daisy, sample_path, sample_path2
):
    track = _free_track(daisy)
    esp32.track(track)
    _open_browser(esp32, sample_path)
    first = int(_load_and_wait(esp32)["lastid"])
    daisy.bind_track(track, first)  # explicit setup, separate from import
    esp32.wait_state(tstate="sample", tid=first)
    before = daisy.tracks()
    esp32.page("SEL", _split(sample_path2)[1])
    second = int(_load_and_wait(esp32)["lastid"])
    assert first != second
    assert {first, second} <= set(daisy.samples())
    assert daisy.tracks() == before
    daisy.unbind_track(track)
    assert {first, second} <= set(daisy.samples()), "imports stay pinned"


@pytest.mark.both
@pytest.mark.sdcard
def test_home_load_and_play_opens_keys_without_mapping(
    esp32,
    daisy,
    sample_path,
):
    track = _free_track(daisy)
    esp32.track(track)
    before, routing = daisy.tracks(), daisy.routing()
    esp32.home()
    esp32.softkey("Load sample")
    esp32.wait_state(mode="Sample", tab="Samples", samples="Card")
    _open_browser(esp32, sample_path)
    esp32.softkey("Load & Play")
    state = esp32.wait_state(
        timeout=25, mode="Play", tab="Perform", view="Keys", tstate="sample"
    )
    sample_id = int(state["tid"])
    assert sample_id in daisy.samples()
    assert int(state["cpreset"]) > 0 and int(state["cvoice"]) > 0
    before[track] = f"sample:{sample_id}"
    assert daisy.tracks() == before
    assert daisy.routing() == routing


@pytest.mark.both
@pytest.mark.sdcard
def test_load_and_play_cancel_then_confirm_preserves_other_tracks(
    esp32, daisy, sample_path, sample_path2
):
    track = _free_track(daisy)
    esp32.track(track)
    _open_browser(esp32, sample_path)
    first = int(_load_and_wait(esp32)["lastid"])
    daisy.bind_track(track, first)
    esp32.wait_state(tstate="sample", tid=first)
    before, routing = daisy.tracks(), daisy.routing()
    esp32.select_file(_split(sample_path2)[1])
    esp32.softkey("Load & Play")
    esp32.wait_state(sk1=f"Replace_T{track + 1}", sk0="Cancel")
    esp32.softkey("Cancel")
    assert daisy.tracks() == before
    esp32.softkey("Load & Play")
    esp32.softkey(f"Replace T{track + 1}")
    state = esp32.wait_state(
        timeout=25, mode="Play", tab="Perform", view="Keys", tstate="sample"
    )
    second = int(state["tid"])
    assert second != first
    assert {first, second} <= set(daisy.samples())
    before[track] = f"sample:{second}"
    assert daisy.tracks() == before
    assert daisy.routing() == routing


@pytest.mark.both
@pytest.mark.sdcard
def test_reimports_reuse_one_pool_entry(esp32, daisy, sample_path):
    before = daisy.tracks()
    _open_browser(esp32, sample_path)
    sample_id = int(_load_and_wait(esp32)["lastid"])
    first = set(daisy.samples())
    for _ in range(20):
        state = _load_and_wait(esp32, timeout=10)
        assert int(state["lastid"]) == sample_id
        assert daisy.tracks() == before
        assert set(daisy.samples()) == first


@pytest.mark.both
@pytest.mark.sdcard
def test_collect_sixteen_samples_without_using_tracks(esp32, daisy):
    before = daisy.tracks()
    _open_browser(esp32, "/Drums/Kicks/bassdr01.wav")
    ids = set()
    names = []
    count = int(esp32.state()["entries"])
    for index in range(count):
        state = esp32.state()
        if state["sel"].lower().endswith(".wav"):
            names.append(state["sel"])
        if len(names) >= 16 or index + 1 == count:
            break
        _shift_softkey(esp32, "Next")  # the Card view keeps Next on Shift
        esp32.wait_state(sel=lambda n: n != "-" and n != state["sel"])
    assert len(names) >= 16, "the bench needs sixteen WAV fixtures"
    for name in names[:16]:
        esp32.select_file(name)
        esp32.wait_state(sel=name)
        ids.add(int(_load_and_wait(esp32)["lastid"]))
        assert daisy.tracks() == before
    assert len(ids) == 16
    assert ids <= set(daisy.samples())


@pytest.mark.daisy
def test_daisy_track_bindings_are_reported_per_track(daisy):
    tracks = daisy.tracks()
    assert len(tracks) == 16
    for state in tracks.values():
        assert state == "empty" or state.startswith(
            ("sample:", "instrument:", "loading:")
        ), state


@pytest.mark.both
@pytest.mark.sdcard
def test_failed_import_preserves_tracks(esp32, daisy, request):
    invalid_path = request.config.getoption("--hil-invalid-sample")
    if not invalid_path:
        pytest.skip("needs an existing invalid WAV via --hil-invalid-sample")
    before = daisy.tracks()
    _open_browser(esp32, invalid_path)
    state = _load_and_wait(esp32, expected_failure=True)
    assert "resident-playable_WAV" in state["status"], state
    assert daisy.tracks() == before
    esp32.tap(20, 400)  # dismiss terminal failure on the scrim


def _xy(value):
    """A STATE `<x>,<y>` centre, for TAP."""
    x, y = value.split(",")
    return int(x), int(y)


@pytest.mark.both
@pytest.mark.sdcard
def test_track_chip_picker_retargets_load_and_play(
    esp32, daisy, sample_path, sample_path2
):
    """The header's Track chip opens the Track picker over the Card view; the
    LOAD & PLAY card names the Track and what it holds, and Load & Play then
    lands on the picked empty Track instead of the occupied one."""
    occupied = _free_track(daisy)
    free = _free_track(daisy, avoid=(occupied,))
    esp32.track(occupied)
    _open_browser(esp32, sample_path)
    first = int(_load_and_wait(esp32)["lastid"])
    daisy.bind_track(occupied, first)
    state = esp32.wait_state(
        tstate="sample",
        tid=first,
        target=lambda t: t.startswith(f"Track_{occupied + 1}_-_")
        and not t.endswith("_-_empty"),
    )
    before, routing = daisy.tracks(), daisy.routing()
    esp32.tap(*_xy(state["trackxy"]))
    esp32.wait_state(page="Choose_Track", pick="1", sk0="Cancel")
    esp32.page("SELECT", free + 1)
    esp32.wait_state(
        mode="Sample",
        tab="Samples",
        samples="Card",
        track=free,
        target=f"Track_{free + 1}_-_empty",
    )
    esp32.select_file(_split(sample_path2)[1])
    esp32.softkey("Load & Play")
    state = esp32.wait_state(
        timeout=25, mode="Play", tab="Perform", view="Keys", tstate="sample"
    )
    second = int(state["tid"])
    assert second != first
    before[free] = f"sample:{second}"
    assert daisy.tracks() == before
    assert daisy.routing() == routing


@pytest.mark.both
@pytest.mark.sdcard
def test_memory_destination_card_opens_the_picker_and_cancel_keeps_the_track(
    esp32, daisy, sample_path
):
    """The Memory view's PLAY ON KEYS card opens the same picker by touch:
    Cancel keeps the Track, a pick moves it, and Play on keys follows."""
    track = _free_track(daisy)
    other = _free_track(daisy, avoid=(track,))
    esp32.track(track)
    _open_browser(esp32, sample_path)
    sample_id = int(_load_and_wait(esp32)["lastid"])
    before, routing = daisy.tracks(), daisy.routing()
    _focus_sample(esp32, sample_id)
    state = esp32.wait_state(target=f"Track_{track + 1}_-_empty")
    esp32.tap(*_xy(state["targetxy"]))
    esp32.wait_state(page="Choose_Track", pick="1")
    esp32.softkey("Cancel")
    state = esp32.wait_state(samples="Memory", track=track)
    esp32.tap(*_xy(state["targetxy"]))
    esp32.wait_state(page="Choose_Track", pick="1")
    esp32.page("SELECT", other + 1)
    esp32.wait_state(
        samples="Memory",
        track=other,
        target=f"Track_{other + 1}_-_empty",
    )
    _focus_sample(esp32, sample_id)
    esp32.softkey("Play on keys")
    state = esp32.wait_state(
        timeout=25, mode="Play", tab="Perform", view="Keys", tstate="sample"
    )
    assert int(state["tid"]) == sample_id
    before[other] = f"sample:{sample_id}"
    assert daisy.tracks() == before
    assert daisy.routing() == routing
