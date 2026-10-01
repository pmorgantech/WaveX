"""Real newlib failure propagation and main/IRQ stack watermark diagnostics."""

import pytest


@pytest.mark.daisy
def test_bounded_heap_failure_and_recovery(daisy):
    before = {k: int(v) for k, v in daisy.cmd("MEMSTATS").items()}
    state = daisy.state()
    assert daisy.cmd("HEAPCHECK") == {}
    after = {k: int(v) for k, v in daisy.cmd("MEMSTATS").items()}
    assert after["heap_total"] >= 16 * 1024
    assert after["heap_total"] == before["heap_total"]
    assert before["heap_peak"] <= after["heap_peak"] <= after["heap_total"]
    assert after["heap_used"] <= after["heap_peak"]
    assert after["heap_fail"] > before["heap_fail"]
    assert 0 < after["stack_free_min"] <= before["stack_free_min"]
    assert after["stack_total"] == before["stack_total"]
    daisy.wait_state(blocks=lambda value: int(value) > int(state["blocks"]))
    assert daisy.state()["underruns"] == state["underruns"]
