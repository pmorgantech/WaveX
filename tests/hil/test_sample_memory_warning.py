"""Sample memory reaches the ESP32 on every heartbeat, for the MEM LOW warning.

The bench pool is far from full, so this checks the figures are live and
consistent, and that the warning agrees with them. The low/clear thresholds
are host-tested (sample_mem_warning_model_test.cpp).
"""

import pytest

MB = 1 << 20


@pytest.mark.both
def test_heartbeat_carries_sample_memory(esp32, daisy):
    st = esp32.wait_state(memtotal=lambda v: int(v) > 0, timeout=5)
    total, free = int(st["memtotal"]), int(st["memfree"])
    largest, retired = int(st["memlargest"]), int(st["memretired"])
    assert 0 < free <= total, st
    assert 0 < largest <= free, st
    assert 0 <= retired <= total - free, st
    low = free * 10 < total or largest < 4 * MB
    clear = free * 100 >= total * 12 and largest >= 5 * MB
    if low:
        assert st["memlow"] == "1", st
    elif clear:
        assert st["memlow"] == "0", st
