"""tests/hil fixtures: board discovery and session-scoped targets.

Runs from the devcontainer with both boards attached and the serial loggers
up (`make test-hil` does the checks). With no board enumerated every test
skips - a laptop run is a no-op, not a failure.

Markers: esp32, daisy, both, sdcard, slow.
"""

import os
import struct
import sys
import time

import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from hil_card_files import CardFiles, new_artifacts  # noqa: E402
from wavex_target import Daisy, Esp32, TargetError  # noqa: E402

REPO_ROOT = os.path.dirname(os.path.dirname(HERE))


@pytest.hookimpl(hookwrapper=True)
def pytest_runtest_makereport(item, call):
    outcome = yield
    setattr(item, "rep_" + call.when, outcome.get_result())


@pytest.fixture(autouse=True)
def card_artifacts(request, quiet_boards):
    """Clean only new HIL-owned files after a passing test body.

    Pre-existing files and failed/skipped-test evidence stay on the card.
    Dependency ordering keeps the session console open through this finalizer.
    """
    if request.node.get_closest_marker("sdcard") is None:
        yield
        return
    daisy = request.getfixturevalue("daisy")
    card = CardFiles(daisy)
    directories = set()
    for option in ("--hil-sample", "--hil-sample2"):
        path = request.config.getoption(option)
        path = path if path.startswith("0:/") else "0:" + path
        parent = path.rsplit("/", 1)[0]
        directories.add("0:/" if parent == "0:" else parent)
    card.idle()
    before = card.inventory(directories)
    known_anomalies = set(card.anomalies)
    yield
    if (
        getattr(request.node, "rep_call", None) is not None
        and request.node.rep_call.passed
    ):
        card.idle()
        after = card.inventory(directories)
        new_anomalies = set(card.anomalies) - known_anomalies
        if new_anomalies:
            raise TargetError(f"new malformed SD entries: {new_anomalies!r}")
        created = new_artifacts(before, after)
        removed = card.remove(created)
        if daisy.run_log:
            for path in removed:
                daisy.run_log.write(f"HIL cleanup removed {path}\n")


def pytest_configure(config):
    for m in ("esp32", "daisy", "both", "sdcard", "slow"):
        config.addinivalue_line(
            "markers",
            f"{m}: needs the {m} target / resource",
        )


def pytest_addoption(parser):
    parser.addoption(
        "--hil-invalid-sample",
        default=os.environ.get("WAVEX_HIL_INVALID_SAMPLE"),
        help="optional existing WAV intentionally rejected by resident import",
    )
    parser.addoption(
        "--hil-slow",
        action="store_true",
        help="run @slow soak tests too",
    )
    parser.addoption(
        "--hil-sample",
        default=os.environ.get(
            "WAVEX_HIL_SAMPLE",
            "/Drums/Kicks/bassdr01.wav",
        ),
        help="card path of a short PCM16 WAV the Load tests use",
    )
    parser.addoption(
        "--hil-sfz",
        default=os.environ.get(
            "WAVEX_HIL_SFZ",
            "/99 - Vintage Sound Library/Minimoog/Saw_Synth_Bass.sfz",
        ),
        help="card path of a small .sfz the Instrument tests import",
    )
    parser.addoption(
        "--hil-sample2",
        default=os.environ.get(
            "WAVEX_HIL_SAMPLE2",
            "/Drums/Kicks/bassdr02.wav",
        ),
        help="a second short PCM16 WAV in the same directory",
    )


def pytest_collection_modifyitems(config, items):
    if config.getoption("--hil-slow"):
        return
    skip = pytest.mark.skip(reason="soak test; pass --hil-slow")
    for item in items:
        if "slow" in item.keywords:
            item.add_marker(skip)


@pytest.fixture(scope="session")
def run_log():
    os.makedirs(os.path.join(REPO_ROOT, "logs"), exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    path = os.path.join(REPO_ROOT, "logs", f"hil-{stamp}.log")
    with open(path, "w") as fh:
        yield fh


def _target(cls, run_log):
    try:
        t = cls(run_log=run_log)
    except TargetError as exc:
        pytest.skip(str(exc))
    if not t.probe():
        pytest.skip(
            f"{t.board}: console did not answer "
            "(image without the harness, or the logger is stale)"
        )
    return t


@pytest.fixture(scope="session")
def esp32(run_log):
    t = _target(Esp32, run_log)
    yield t
    t.close()


@pytest.fixture(scope="session")
def daisy(run_log, request):
    t = _target(Daisy, run_log)
    # Voice editor messages need the ESP32's view of a Track's Voice
    # (Daisy.voice_address); a Daisy-only bench simply has no peer.
    try:
        t.peer = request.getfixturevalue("esp32")
        t.peer.daisy = t  # helpers that only get the ESP32 reach it too
    except pytest.skip.Exception:
        t.peer = None
    yield t
    t.close()


@pytest.fixture(autouse=True)
def quiet_boards(request):
    """Every test starts with nothing held, playing or half-pressed.

    A test that died mid-note leaves a press nobody released (the Daisy
    frees the OLDEST press of a pitch, so the next test's off would free the
    dead one), a running transport, or Shift down. Both boards are only
    touched when the test uses them.
    """
    uses = set(request.fixturenames)
    if "daisy" in uses:
        daisy = request.getfixturevalue("daisy")
        daisy.all_notes_off()
        daisy.msg(0x50, struct.pack("<BBBBHH", 0, 0, 0, 0, 12000, 0))
        daisy.mark_baseline()
    if "esp32" in uses:
        esp32 = request.getfixturevalue("esp32")
        if esp32.state().get("shift") == "1":
            esp32.key("SHIFT")
    yield


@pytest.fixture
def sample_path(request):
    return request.config.getoption("--hil-sample")


@pytest.fixture
def sample_path2(request):
    return request.config.getoption("--hil-sample2")


@pytest.fixture
def sfz_path(request):
    return request.config.getoption("--hil-sfz")


@pytest.fixture
def at_perform(esp32):
    """Every UI test starts and ends on Play -> Perform (not the boot page)."""
    esp32.perform()
    esp32.wait_state(mode="Play", tab="Perform")
    yield esp32
    esp32.perform()
    esp32.wait_state(mode="Play", tab="Perform", depth="1", shift="0")
