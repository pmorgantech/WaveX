"""Voice browser selection and the ESP32's UART receive path.

Selecting a file in Voice > Voices > Import... > From file... asks the Daisy to
probe it, and the page waits on that one terminal reply. The reply used to be
lost about half the time: the Daisy's burst of browse pages arrived while the
ESP32 had interrupts masked for a display cache writeback, the UART's 128-byte
hardware FIFO overflowed, and the frame in flight was dropped (voice-preset
roadmap, Recorded concerns). The writeback is chunked now, so the link stays
clean, and a lost reply is asked for again within a bounded time anyway.
"""

import os
import time

import pytest
from wavex_target import reset_sounds

MSG_VOICE_STATUS = 0x61  # D->E: PROBING and the terminal PROBE_COMPLETE
SLOT = 128
LABEL = f"Import to slot {SLOT}".replace(" ", "_")
# The first ask is answered in well under a second on the bench card; a retry
# only starts after the browser's 2.5 s.
PROMPT = 2.4


@pytest.fixture(autouse=True)
def clean_sounds(esp32, daisy):
    esp32.perform()
    reset_sounds(esp32, daisy)
    yield
    esp32.drop_next(MSG_VOICE_STATUS, 0)
    esp32.perform()
    reset_sounds(esp32, daisy)  # an import leaves a Voice and its samples


def _open_listing(esp, sfz_path):
    folder, name = os.path.split(sfz_path)
    esp.open_voice_browser(SLOT)
    time.sleep(1.0)  # let the listing the browser opens with settle
    esp.page("DIR", folder)
    esp.wait_state(
        timeout=8.0,
        dir=folder.replace(" ", "_"),
        entries=lambda n: int(n) > 1,
    )
    return name


def _leave(esp):
    esp.key("BACK")
    time.sleep(0.5)
    esp.perform()


@pytest.mark.both
@pytest.mark.sdcard
def test_selecting_a_voice_file_never_overflows_the_uart(esp32, sfz_path):
    esp = esp32
    before = esp.link_stats()
    for _ in range(12):
        name = _open_listing(esp, sfz_path)
        started = time.monotonic()
        esp.select_file(name)
        esp.wait_state(timeout=PROMPT, sel=name, sk2=LABEL, sk2en="1")
        assert time.monotonic() - started < PROMPT
        _leave(esp)
    after = esp.link_stats()
    assert after["rx"] > before["rx"] + 12  # the listings really arrived
    for counter in ("fifoovf", "ringfull", "crc", "queueovf", "seqdrop"):
        assert after[counter] == before[counter], (counter, before, after)


@pytest.mark.both
@pytest.mark.sdcard
def test_a_lost_probe_reply_is_asked_for_again(esp32, sfz_path):
    esp = esp32
    name = _open_listing(esp, sfz_path)
    # Lose the Daisy's PROBING status and the one terminal reply that follows.
    assert esp.drop_next(MSG_VOICE_STATUS, 2) == 2
    started = time.monotonic()
    esp.select_file(name)
    esp.wait_state(timeout=10.0, sel=name, sk2=LABEL, sk2en="1")
    waited = time.monotonic() - started
    assert waited >= PROMPT, f"enabled in {waited:.1f} s: nothing was lost"
    assert waited < 8.0, waited
    # The page is usable: the import goes through.
    esp.softkey(f"Import to slot {SLOT}")
    esp.wait_state(
        timeout=30.0,
        status=lambda s: s.startswith("Imported_into_slot"),
    )


@pytest.mark.both
@pytest.mark.sdcard
def test_a_probe_never_answered_gives_up_and_can_be_retried(esp32, sfz_path):
    esp = esp32
    name = _open_listing(esp, sfz_path)
    assert esp.drop_next(MSG_VOICE_STATUS, 255) == 255
    esp.select_file(name)
    state = esp.wait_state(
        timeout=20.0,
        status=lambda s: "timed_out" in s.lower(),
    )
    assert state["sk2en"] == "0", state  # no Import on an unread file
    # Selecting the file again starts a fresh probe once replies flow.
    assert esp.drop_next(MSG_VOICE_STATUS, 0) == 0
    esp.enc(1)  # NAV_A walks the listing
    time.sleep(0.5)
    esp.select_file(name)
    esp.wait_state(timeout=PROMPT, sel=name, sk2=LABEL, sk2en="1")
