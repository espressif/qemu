"""Emulator tests for ROM UART download mode and esptool flashing."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from harness.qemu_runner import alloc_tcp_port, wait_for_tcp_port

FLASH_SIZE_BYTES = 4 * 1024 * 1024


def _run_esptool(args: list[str], *, timeout: float = 120.0) -> subprocess.CompletedProcess[str]:
    cmd = [sys.executable, "-m", "esptool", *args]
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if res.returncode != 0:
        raise AssertionError(
            f"esptool failed (rc={res.returncode}): {' '.join(cmd)}\n"
            f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}"
        )
    return res


def _expected_rev(rev: str) -> str:
    return rev if "." in rev else f"{rev}.0"


@pytest.mark.no_icount
def test_esptool_read_mac(chip, qemu_launcher, tmp_path: Path):
    flash_img = tmp_path / f"{chip.name}_blank.bin"
    flash_img.write_bytes(b"\xff" * FLASH_SIZE_BYTES)

    tcp_port = alloc_tcp_port()
    qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        serial_mode=f"tcp:127.0.0.1:{tcp_port},server,nowait",
        extra_args=(
            "-global",
            f"driver={chip.name}.gpio,property=strap_mode,value={chip.strap_mode}",
        ),
    )
    wait_for_tcp_port(tcp_port, timeout=15.0)

    res = _run_esptool(
        [
            "--port",
            f"socket://127.0.0.1:{tcp_port}",
            "--no-stub",
            "--chip",
            chip.name,
            "--before",
            "no-reset",
            "--after",
            "no-reset",
            "read-mac",
        ],
        timeout=30.0,
    )
    assert f"Chip type:          {chip.esptool_chip_info}" in res.stdout


@pytest.mark.no_icount
def test_esptool_write_flash_and_boot(chip, firmware_build, qemu_launcher, tmp_path: Path):
    """Flash bootloader, partition table, and boot_smoke over UART download mode and boot it."""
    flash_img = tmp_path / f"{chip.name}_flashed.bin"
    flash_img.write_bytes(b"\xff" * FLASH_SIZE_BYTES)

    tcp_port = alloc_tcp_port()
    dl_dut = qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        serial_mode=f"tcp:127.0.0.1:{tcp_port},server,nowait",
        extra_args=(
            "-global",
            f"driver={chip.name}.gpio,property=strap_mode,value={chip.strap_mode}",
        ),
    )
    wait_for_tcp_port(tcp_port, timeout=15.0)

    flash_args: list[str] = []
    for offset, bin_path in firmware_build.flash_files("boot_smoke").items():
        flash_args.extend([hex(offset), str(bin_path)])

    _run_esptool(
        [
            "--port",
            f"socket://127.0.0.1:{tcp_port}",
            "--no-stub",
            "--chip",
            chip.name,
            "--before",
            "no-reset",
            "--after",
            "no-reset",
            "write-flash",
            "--flash-size",
            "4MB",
            *flash_args,
        ],
        timeout=120.0,
    )

    # Shut down download-mode QEMU so flash writes are flushed before normal boot.
    dl_dut.verify_and_shutdown()

    boot_dut = qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        icount="shift=3",
    )
    boot_dut.expect_exact(
        f"BOOT_SMOKE target={chip.name} cores={chip.cores} rev={_expected_rev(chip.rev)}",
        timeout=60,
    )
    boot_dut.expect_exact("BOOT_SMOKE_PASS", timeout=30)
