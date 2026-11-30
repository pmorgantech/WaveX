"""Clean up card through the Storage page: scan, confirm, delete.

Plants a save temporary, a partial WAV and an unrelated file (all HIL-owned
names), scans, checks the scan deleted nothing, confirms, then checks only the
first two are gone. Confirming also removes any other leftover temporaries or
partial WAVs already on the bench card: that is what the operation is for.
"""

import random

import pytest
from hil_card_files import CardFiles

FR_OK, FR_NO_FILE = 0, 4
CLEANUP_DONE = 4


def _create(daisy, path, size):
    reply = daisy.cmd("SDPATH", "CREATE", CardFiles.encoded(path), size)
    return int(reply["result"])


def _stat(daisy, path):
    return int(daisy.cmd("SDPATH", "STAT", CardFiles.encoded(path))["result"])


@pytest.mark.both
@pytest.mark.sdcard
def test_clean_up_scans_then_deletes_only_leftovers(esp32, daisy):
    tag = f"{random.getrandbits(32):08x}"
    temp = f"0:/wavex/HIL_cleanup-{tag}.tmp"
    # recordings/ exists on every card the recorder has used; samples/ may not.
    wav = f"0:/wavex/recordings/HIL_cleanup {tag}.wav"
    keep = f"0:/wavex/recordings/HIL_cleanup {tag}.txt"
    for path, size in ((temp, 64), (wav, 44), (keep, 16)):
        assert _create(daisy, path, size) == FR_OK, path

    esp32.open_mode("System", "Storage")
    esp32.wait_state(storageoffline=0, timeout=5)
    esp32.softkey("Clean up...")
    st = esp32.wait_state(cleanconfirm=1, timeout=60)
    assert int(st["cleantemps"]) >= 1, st
    assert int(st["cleanwavs"]) >= 1, st
    for path in (temp, wav, keep):
        assert _stat(daisy, path) == FR_OK, ("a scan deleted", path)

    esp32.softkey("Delete files")
    st = esp32.wait_state(cleanours=1, cleanstate=CLEANUP_DONE, timeout=120)
    assert st["cleanerror"] == "0", st
    assert int(st["cleandeleted"]) >= 2, st
    assert _stat(daisy, temp) == FR_NO_FILE
    assert _stat(daisy, wav) == FR_NO_FILE
    assert _stat(daisy, keep) == FR_OK
