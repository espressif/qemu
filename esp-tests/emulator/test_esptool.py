"""Emulator tests for ROM UART download mode and esptool flashing."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

from harness.capabilities import eval_requires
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


def _strap_args(chip) -> tuple[str, str]:
    val = f"driver={chip.name}.gpio,property=strap_mode,value={chip.strap_mode}"
    return ("-global", val)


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
        extra_args=_strap_args(chip),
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
    assert "Detected crystal freq" not in res.stdout + res.stderr
    if eval_requires("SOC_XTAL_SUPPORT_48M == 1", chip.name):
        expected_xtal = "48MHz"
    elif eval_requires("SOC_XTAL_SUPPORT_32M == 1", chip.name):
        expected_xtal = "32MHz"
    else:
        expected_xtal = "40MHz"
    assert f"Crystal frequency:  {expected_xtal}" in res.stdout


@pytest.mark.no_icount
def test_esptool_read_mac_high_baud(chip, qemu_launcher, tmp_path: Path):
    """Connect in ROM download mode (--no-stub) and switch to 921600 baud."""
    flash_img = tmp_path / f"{chip.name}_blank.bin"
    flash_img.write_bytes(b"\xff" * FLASH_SIZE_BYTES)

    tcp_port = alloc_tcp_port()
    qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        serial_mode=f"tcp:127.0.0.1:{tcp_port},server,nowait",
        extra_args=_strap_args(chip),
    )
    wait_for_tcp_port(tcp_port, timeout=15.0)

    res = _run_esptool(
        [
            "--port",
            f"socket://127.0.0.1:{tcp_port}",
            "--no-stub",
            "--chip",
            chip.name,
            "--baud",
            "921600",
            "--before",
            "no-reset",
            "--after",
            "no-reset",
            "read-mac",
        ],
        timeout=30.0,
    )
    assert f"Chip type:          {chip.esptool_chip_info}" in res.stdout
    assert "Changing baud rate to 921600..." in res.stdout
    assert "Changed." in res.stdout


@pytest.mark.parametrize("icount", ["shift=3", "shift=5"])
def test_esptool_read_mac_icount(
    chip, qemu_launcher, tmp_path: Path, icount: str
):
    """Connect in ROM download mode under -icount virtual time."""
    flash_img = tmp_path / f"{chip.name}_blank.bin"
    flash_img.write_bytes(b"\xff" * FLASH_SIZE_BYTES)

    tcp_port = alloc_tcp_port()
    qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        icount=icount,
        serial_mode=f"tcp:127.0.0.1:{tcp_port},server,nowait",
        extra_args=_strap_args(chip),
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
@pytest.mark.requires('QEMU_ARCH == "xtensa"')
def test_esptool_stub_write_flash(chip, qemu_launcher, tmp_path: Path):
    """Upload the stub flasher, write a payload to flash, and verify hash."""
    flash_img = tmp_path / f"{chip.name}_stub_flashed.bin"
    flash_img.write_bytes(b"\xff" * FLASH_SIZE_BYTES)
    payload_bytes = bytes(i & 0xFF for i in range(16 * 1024))
    payload = tmp_path / f"{chip.name}_payload.bin"
    payload.write_bytes(payload_bytes)

    tcp_port = alloc_tcp_port()
    dl_dut = qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        serial_mode=f"tcp:127.0.0.1:{tcp_port},server,nowait",
        extra_args=_strap_args(chip),
    )
    wait_for_tcp_port(tcp_port, timeout=15.0)

    res = _run_esptool(
        [
            "--port",
            f"socket://127.0.0.1:{tcp_port}",
            "--chip",
            chip.name,
            "--baud",
            "115200",
            "--before",
            "no-reset",
            "--after",
            "no-reset",
            "write-flash",
            "--flash-size",
            "4MB",
            "0x10000",
            str(payload),
        ],
        timeout=60.0,
    )
    assert "Stub flasher running." in res.stdout
    assert "Hash of data verified." in res.stdout

    dl_dut.verify_and_shutdown()
    written = flash_img.read_bytes()[0x10000 : 0x10000 + len(payload_bytes)]
    assert written == payload_bytes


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
