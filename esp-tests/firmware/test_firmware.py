"""Firmware smoke tests exercising the cmakev2 multi-binary build and strict QEMU harness."""

from __future__ import annotations

from pathlib import Path

import pytest


def test_boot_smoke(chip, run_firmware):
    dut = run_firmware("boot_smoke")
    dut.expect_exact(f"BOOT_SMOKE target={chip.name}", timeout=60)
    dut.expect_exact("BOOT_SMOKE_PASS", timeout=30)


def test_unity_smoke(chip, run_firmware):
    dut = run_firmware("unity_smoke")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires("SOC_CPU_CORES_NUM > 1")
def test_multicore_boot_smoke(chip, run_firmware):
    dut = run_firmware("boot_smoke")
    dut.expect_exact(f"BOOT_SMOKE target={chip.name} cores={chip.cores}", timeout=60)
    dut.expect_exact("BOOT_SMOKE_PASS", timeout=30)


def test_storage_crypto_smoke(chip, run_firmware):
    dut = run_firmware("storage_crypto_smoke")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires("QEMU_HWLP == 1 and QEMU_PIE == 1")
def test_pie_hwlp_smoke(chip, run_firmware):
    dut = run_firmware("pie_hwlp_smoke")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 3


@pytest.mark.requires("QEMU_EMAC == 1")
def test_emac_smoke(chip, run_firmware):
    dut = run_firmware("emac_smoke")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 1


@pytest.mark.requires("QEMU_SDMMC == 1")
def test_sdmmc_smoke(chip, run_firmware, tmp_path: Path):
    sd_img = tmp_path / f"{chip.name}_sdcard.bin"
    with sd_img.open("wb") as f:
        f.truncate(16 * 1024 * 1024)
    dut = run_firmware(
        "sdmmc_smoke",
        extra_args=("-drive", f"file={sd_img},if=sd,format=raw"),
    )
    dut.expect_unity_test_output(timeout=90)
    assert len(dut.testsuite.testcases) == 1
