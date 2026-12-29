"""Firmware tests for CLIC edge-triggered interrupt delivery."""

from __future__ import annotations

import pytest


@pytest.mark.requires("SOC_INT_CLIC_SUPPORTED == 1")
def test_clic_edge(chip, run_firmware):
    dut = run_firmware("clic_edge")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2
