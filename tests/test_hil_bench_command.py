"""Reboot commands must work when HIL already runs inside the devcontainer."""

import sys
from pathlib import Path
from unittest.mock import Mock

import pytest

sys.path.insert(0, str(Path(__file__).parent / "hil"))
import test_rom_waveforms as rom  # noqa: E402


@pytest.mark.parametrize("inside", [True, False])
def test_bench_routes_commands_to_the_devcontainer(monkeypatch, inside):
    if inside:
        monkeypatch.setenv("WAVEX_DEVCONTAINER", "1")
    else:
        monkeypatch.delenv("WAVEX_DEVCONTAINER", raising=False)
    run = Mock()
    monkeypatch.setattr(rom.subprocess, "run", run)
    rom._bench("make", "logs-stop", timeout=17)
    expected = ["make", "logs-stop"]
    if not inside:
        expected = [
            "docker",
            "exec",
            "-w",
            "/workspaces/WaveX",
            rom.CONTAINER,
            *expected,
        ]
    assert run.call_args.args == (expected,)
    assert run.call_args.kwargs["cwd"] == Path(__file__).resolve().parents[1]
    assert run.call_args.kwargs["timeout"] == 17
