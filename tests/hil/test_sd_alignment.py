"""SD transfers from buffers that are not word or cache-line aligned.

SDMMC1's IDMA ignores address bits [1:0], so FatFs' direct multi-sector path
(user buffer + partial-sector head) would land 1-3 bytes away from where it
was asked. The diskio wrapper copies such transfers through an aligned SDRAM
buffer; this drives the write probe two bytes off a cache line and checks the
readback is exact and that both directions went through the bounce.

Run after a fresh boot on mounted test media, with other storage work idle.
"""

import time

import pytest
from hil_card_files import CardFiles


def _probe(daisy, *args):
    daisy.cmd("SDTEST", "START", *args)
    deadline = time.monotonic() + 15
    while True:
        status = daisy.cmd("SDTEST", "STATUS")
        if status["busy"] == "0":
            return status
        assert time.monotonic() < deadline, status
        time.sleep(0.05)


@pytest.mark.daisy
@pytest.mark.sdcard
@pytest.mark.parametrize("chunk,prefix", [(4096, 0), (4096, 44), (512, 44)])
def test_misaligned_buffer_reads_back_exactly(daisy, chunk, prefix):
    fresh = "Fresh boot required after SD faults"
    assert daisy.cmd("SDIO")["valid"] == "0", fresh
    before = daisy.cmd("SDIO", "RESET")
    assert before["bounce_r"] == "0" and before["bounce_w"] == "0", before
    status = _probe(daisy, 65536, chunk, 2, prefix, 0, 0, 0)
    assert status["phase"] == "9", status
    assert status["offset"] == "65536", status
    after = daisy.cmd("SDIO")
    assert after["valid"] == "0", after
    # 512-byte writes after a 44-byte prefix straddle two sectors and go
    # through FatFs' own sector buffer, never the direct path.
    if chunk == 4096:
        assert int(after["bounce_w"]) > 0, after
    assert int(after["bounce_r"]) > 0, after


@pytest.mark.daisy
@pytest.mark.sdcard
def test_without_the_guard_the_transfer_lands_two_bytes_early(daisy):
    """The hazard the guard exists for, reproduced with it turned off.

    A shift-2 write puts the file two bytes late and a shift-2 read moves it
    back, so the two errors cancel except at the end of each read: the last
    two bytes of the first 4 KiB chunk are never written and still hold the
    last write chunk's bytes. If this starts passing, the IDMA has changed
    behaviour and the guard may no longer be needed.
    """
    fresh = "Fresh boot required after SD faults"
    assert daisy.cmd("SDIO")["valid"] == "0", fresh
    initial = daisy.cmd("SDIO", "INFO")["mode"]
    daisy.cmd("SDIO", "MODE", int(initial) | 8)
    try:
        status = _probe(daisy, 65536, 4096, 2, 0, 0, 0, 0)
    finally:
        daisy.cmd("SDIO", "MODE", int(initial) & ~8)
    path = "0:" + status["path"]
    try:
        assert status["phase"] == "10", status
        assert status["result"] == "103", status  # readback mismatch
        assert status["offset"] == "4094", status
        assert daisy.cmd("SDIO")["valid"] == "0"
    finally:
        CardFiles(daisy).command("UNLINK", path)
