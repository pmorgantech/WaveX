"""A clean card can have exactly one saved Voice available for import."""

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).parent / "hil"))
from wavex_target import Esp32, TargetError  # noqa: E402


class VoiceBrowser(Esp32):
    def __init__(self, entries):
        self.board = "esp32"
        self.snapshot = {"entries": str(entries)}
        self.selected = None
        self.imported = None

    def open_voice_browser(self, slot):
        self.slot = slot

    def page(self, verb, folder):
        assert verb == "DIR"
        self.snapshot["dir"] = folder

    def state(self):
        return self.snapshot

    def wait_state(self, timeout=5.0, **conditions):
        return super().wait_state(timeout=0.01, **conditions)

    def select_file(self, name):
        self.selected = name
        self.snapshot.update(
            sel=name.replace(" ", "_"),
            sk2=f"Import_to_slot_{self.slot}",
            sk2en="1",
        )

    def softkey(self, label):
        self.imported = label
        self.snapshot["status"] = f"Imported_into_slot_{self.slot}"


@pytest.mark.parametrize("entries", [1, 20])
def test_voice_import_accepts_a_nonempty_listing(monkeypatch, entries):
    monkeypatch.setattr("wavex_target.time.sleep", lambda _: None)
    browser = VoiceBrowser(entries)
    result = browser.import_voice("/wavex/voices/Only Voice.wxv", slot=7)
    assert browser.selected == "Only Voice.wxv"
    assert browser.imported == "Import to slot 7"
    assert result["status"] == "Imported_into_slot_7"


def test_voice_import_waits_for_an_empty_listing(monkeypatch):
    monkeypatch.setattr("wavex_target.time.sleep", lambda _: None)
    browser = VoiceBrowser(0)
    with pytest.raises(TargetError, match="state never met"):
        browser.import_voice("/wavex/voices/Only Voice.wxv")
    assert browser.selected is None
    assert browser.imported is None
