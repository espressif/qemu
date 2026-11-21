"""QEMU-only emulator smoke tests verifying ROM boot, QMP control, and clean exit."""

from __future__ import annotations

import pytest


@pytest.mark.no_icount
def test_rom_download_greeting(chip, qemu_launcher):
    dut = qemu_launcher(
        chip,
        extra_args=(
            "-global",
            f"driver={chip.name}.gpio,property=strap_mode,value={chip.strap_mode}",
        ),
    )
    dut.expect_exact(chip.rom_greeting, timeout=30)
    dut.expect_exact(chip.rom_rstboot, timeout=30)


@pytest.mark.no_icount
def test_qmp_query_status(chip, qemu_launcher):
    dut = qemu_launcher(
        chip,
        extra_args=(
            "-global",
            f"driver={chip.name}.gpio,property=strap_mode,value={chip.strap_mode}",
        ),
    )
    dut.expect_exact(chip.rom_greeting, timeout=30)
    status = dut.qemu.qmp_execute_cmd("query-status")
    assert status["running"] is True
    assert status["status"] == "running"
