"""Cleanup selection must not turn a passing HIL test into library deletion."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).parent / "hil"))
from hil_card_files import CardFiles, is_test_owned, new_artifacts  # noqa: E402,E501
from wavex_target import TargetError  # noqa: E402


@pytest.mark.parametrize(
    "name",
    [
        "HIL Voice.wxv",
        ".HIL pat-123.tmp",
        "HILB 123.wxb",
        "HILPB 123",
        "HIL16 123.wxv",
        "HIL_test.wav",
    ],
)
def test_owned_names(name):
    assert is_test_owned("0:/wavex/voices/" + name)


@pytest.mark.parametrize(
    "name", ["Hilda.wav", "CHILL.wav", "My HIL Voice.wxv", "Hilary"]
)
def test_user_names(name):
    assert not is_test_owned("0:/wavex/voices/" + name)


@pytest.mark.parametrize(
    "path",
    [
        "/a",
        "1:/a",
        "0://a",
        "0:/../a",
        "0:/a/./b",
        "0:/a/",
        "0:/a\\b",
        "0:/a\0b",
        "0:/a:b",
        "0:/" + "a" * 253,
    ],
)
def test_noncanonical_paths(path):
    with pytest.raises(ValueError):
        CardFiles.encoded(path)


def test_inventory_owns_portable_children_but_does_not_walk_library():
    directory = {"directory": True, "size": 0}
    file = {"directory": False, "size": 10}
    # An unlisted path fails, detecting accidental library traversal.
    tree = {
        "0:/": [
            ("wavex", directory),
            ("Library", directory),
            ("DIAG", directory),
        ],
        "0:/wavex": [("voices", directory)],
        "0:/wavex/voices": [("HIL portable", directory), ("User.wxv", file)],
        "0:/wavex/voices/HIL portable": [("User.wav", file)],
        "0:/DIAG": [("probe.wxv", file)],
    }
    card = CardFiles(None)
    card.listing = lambda path: tree[path]
    found = card.inventory(exact_roots=["0:/DIAG"])
    assert set(found) == {
        "0:/DIAG",
        "0:/DIAG/probe.wxv",
        "0:/wavex/voices/HIL portable",
        "0:/wavex/voices/HIL portable/User.wav",
    }


def test_cleanup_preserves_existing_evidence_and_deletes_children_first():
    before = {"0:/HIL old.wxv": {}}
    after = {**before, "0:/HIL new": {}, "0:/HIL new/sample.wav": {}}
    created = new_artifacts(before, after)
    calls = []
    card = CardFiles(None)

    def command(op, path):
        calls.append((op, path))
        return {"result": "0" if op == "UNLINK" else "4"}

    card.command = command
    assert card.remove(created) == ["0:/HIL new/sample.wav", "0:/HIL new"]
    assert all(path != "0:/HIL old.wxv" for _, path in calls)


def test_existing_fat_path_with_changed_case_is_not_new():
    assert new_artifacts({"0:/HIL OLD.WXV": {}}, {"0:/HIL old.wxv": {}}) == {}


def test_inventory_records_malformed_entries_without_traversing_or_deleting():
    card = CardFiles(None)
    bad = "\x0fÿÿÿ.\x0fÿÿ"
    card.listing = lambda path: (
        [(bad, {"directory": True, "size": 123})] if path == "0:/" else []
    )
    assert card.inventory() == {}
    assert "0:/" + bad in card.entries
    assert "0:/" + bad in card.anomalies


def test_malformed_portable_directory_is_preserved_whole():
    card = CardFiles(None)
    folder = "0:/HIL project"
    tree = {
        "0:/": [("HIL project", {"directory": True, "size": 0})],
        "0:/wavex": [],
        folder: [
            ("sounds.wxb", {"directory": False, "size": 42}),
            ("WXCF\x06", {"directory": False, "size": 842543924}),
            ("9343858", {"directory": False, "size": 8}),
        ],
    }
    card.listing = lambda path: tree[path]
    assert card.inventory() == {}
    assert card.protected_dirs == {folder}
    assert len(card.anomalies) == 2


def test_explicit_cleanup_continues_and_reports_unremovable_paths():
    card = CardFiles(None)
    card.command = lambda op, path: {
        "result": "7" if path.endswith("z") else "0" if op == "UNLINK" else "4"
    }
    errors = {}
    removed = card.remove(
        {"0:/HIL a": {}, "0:/HIL z": {}},
        on_error=lambda path, error: errors.update({path: error}),
    )
    assert removed == ["0:/HIL a"]
    assert set(errors) == {"0:/HIL z"}


def test_cleanup_stops_on_failure_and_records_completed_removals():
    card = CardFiles(None)
    card.command = lambda op, path: {
        "result": "7" if path.endswith("a") else "0" if op == "UNLINK" else "4"
    }
    recorded = []
    with pytest.raises(TargetError, match="FatFs 7"):
        card.remove(
            {"0:/HIL a": {}, "0:/HIL z": {}},
            lambda paths: recorded.append(paths[:]),
        )
    assert recorded == [["0:/HIL z"]]
    for root in ("0:/", "0:/wavex"):
        with pytest.raises(ValueError):
            card.remove({root: {}})
