"""Firmware tests for legacy INTC / PLIC interrupt delivery and arbitration."""

from __future__ import annotations

import pytest


@pytest.mark.requires('QEMU_ARCH == "riscv32" and SOC_INT_CLIC_SUPPORTED != 1')
def test_intc_edge(chip, run_firmware):
    dut = run_firmware("intc_edge")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 5


@pytest.mark.requires('QEMU_ARCH == "riscv32" and SOC_INT_CLIC_SUPPORTED != 1')
def test_intc_prio(chip, run_firmware):
    dut = run_firmware("intc_prio")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 5
