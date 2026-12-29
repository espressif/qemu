"""Custom-config firmware tests: QIO flash, PSRAM (basic, octal, timing tuning, XIP), and flash encryption."""

from __future__ import annotations

import random
import struct
import subprocess
import sys
from pathlib import Path

import pytest

from harness.firmware_builder import merge_raw_binaries
from harness.qemu_runner import alloc_tcp_port, wait_for_tcp_port

FLASH_ENC_IMAGE_SIZE = 4 * 1024 * 1024


def _run_tool(cmd: list[str], *, timeout: float = 60.0) -> None:
    res = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    if res.returncode != 0:
        raise AssertionError(
            f"Command failed (rc={res.returncode}): {' '.join(cmd)}\n"
            f"STDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}"
        )


def test_qio_flash(chip, run_custom_firmware):
    dut = run_custom_firmware("qio_flash.c", flash_size="4MB")
    dut.expect(r"SPI Mode\s+:\s+QIO|flash io:\s+qio", timeout=60)
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires("SOC_SPIRAM_SUPPORTED == 1")
def test_psram_basic(chip, run_custom_firmware):
    # ESP32 default CONFIG_SPIRAM_CACHE_WORKAROUND runs a dual-core TG1WDT livelock
    # high-level ISR that requires concurrent cores (MTTCG) instead of single-threaded icount.
    kwargs = {"icount": None} if chip.name == "esp32" else {}
    dut = run_custom_firmware(
        "psram_basic.c",
        extra_args=chip.psram_qemu_args,
        **kwargs,
    )
    dut.expect_unity_test_output(timeout=30)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires(
    "SOC_SPIRAM_SUPPORTED == 1 and SOC_MEMSPI_TIMING_TUNING_BY_MSPI_DELAY == 1"
)
@pytest.mark.parametrize(
    ("speed_mhz", "extra_config"),
    [
        (80, ("CONFIG_SPIRAM_SPEED_80M=y", "CONFIG_ESPTOOLPY_FLASHFREQ_80M=y")),
        (
            120,
            (
                "CONFIG_SPIRAM_SPEED_80M=n",
                "CONFIG_SPIRAM_SPEED_120M=y",
                "CONFIG_ESPTOOLPY_FLASHFREQ_80M=n",
                "CONFIG_ESPTOOLPY_FLASHFREQ_120M=y",
                "CONFIG_SPI_FLASH_HPM_AUTO=n",
                "CONFIG_SPI_FLASH_HPM_ENA=y",
                "CONFIG_SPI_FLASH_HPM_DC_AUTO=n",
                "CONFIG_SPI_FLASH_HPM_DC_DISABLE=y",
            ),
        ),
    ],
    ids=["80M", "120M"],
)
def test_psram_timing_tuning(chip, run_custom_firmware, speed_mhz, extra_config):
    dut = run_custom_firmware(
        "psram_timing_tuning.c",
        extra_config=extra_config,
        variant=f"{speed_mhz}m",
        extra_args=chip.psram_qemu_args,
    )
    if speed_mhz == 120:
        dut.expect_exact("Enter psram timing tuning", timeout=60)
    dut.expect_exact(f"Speed: {speed_mhz}MHz", timeout=60)
    dut.expect_exact(f"PSRAM_TIMING_SPEED_MHZ={speed_mhz}", timeout=60)
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires("SOC_SPIRAM_XIP_SUPPORTED == 1")
def test_psram_xip(chip, run_custom_firmware):
    dut = run_custom_firmware(
        "psram_xip.c",
        extra_args=chip.psram_qemu_args,
    )
    dut.expect(r"(\.text xip on psram|Instructions copied and mapped to SPIRAM)", timeout=60)
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires("SOC_SPI_MEM_SUPPORT_FLASH_OPI_MODE == 1")
def test_psram_octal_qio(chip, run_custom_firmware):
    dut = run_custom_firmware(
        "psram_octal_qio.c",
        flash_size="8MB",
        extra_args=("-m", "8M", "-global", "ssi_psram.is_octal=true"),
    )
    dut.expect(r"SPI Mode\s+:\s+QIO|flash io:\s+qio", timeout=60)
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires("SOC_FLASH_ENC_SUPPORTED == 1")
@pytest.mark.no_icount
def test_flash_encryption(chip, build_custom_firmware_app, qemu_launcher, tmp_path: Path):
    fw = build_custom_firmware_app("flash_encryption.c")

    key_file = tmp_path / "flash_enc_key.bin"
    key_file.write_bytes(random.Random(0).randbytes(32))

    fe = chip.flash_encryption
    encrypted_segments: list[tuple[int, Path]] = []
    for idx, (offset, bin_path) in enumerate(fw.flash_files().items()):
        enc_path = tmp_path / f"enc_{idx}_{bin_path.name}"
        cmd = [sys.executable, "-m", "espsecure", "encrypt-flash-data"]
        if fe.scheme:
            cmd.append(fe.scheme)
        cmd.extend(
            [
                "--keyfile",
                str(key_file),
                "--address",
                hex(offset),
                "--output",
                str(enc_path),
                str(bin_path),
            ]
        )
        _run_tool(cmd)
        encrypted_segments.append((offset, enc_path))

    flash_img = tmp_path / f"{chip.name}_flash_enc.bin"
    merge_raw_binaries(flash_img, FLASH_ENC_IMAGE_SIZE, encrypted_segments)

    efuse_img = tmp_path / f"{chip.name}_efuse.bin"
    efuse_img.write_bytes(chip.efuse_bytes())

    tcp_port = alloc_tcp_port()
    dl_dut = qemu_launcher(
        chip,
        image_path=flash_img,
        efuse_path=efuse_img,
        serial_mode=f"tcp:127.0.0.1:{tcp_port},server,nowait",
        extra_args=(
            "-global",
            f"driver={chip.name}.gpio,property=strap_mode,value={chip.strap_mode}",
        ),
    )
    wait_for_tcp_port(tcp_port, timeout=15.0)
    port_url = f"socket://127.0.0.1:{tcp_port}"

    for efuse_kv in fe.efuses:
        name, val = efuse_kv.split("=", 1)
        _run_tool(
            [
                sys.executable,
                "-m",
                "espefuse",
                "--chip",
                chip.name,
                "--do-not-confirm",
                "--before",
                "no-reset",
                "-p",
                port_url,
                "burn-efuse",
                name,
                val,
            ]
        )

    burn_key_cmd = [
        sys.executable,
        "-m",
        "espefuse",
        "--chip",
        chip.name,
        "--do-not-confirm",
        "--before",
        "no-reset-no-sync",
        "-p",
        port_url,
        "burn-key",
        fe.key_block,
        str(key_file),
    ]
    if fe.key_type:
        burn_key_cmd.append(fe.key_type)
    _run_tool(burn_key_cmd)

    # Flush burned eFuses to disk before launching flash-boot QEMU.
    dl_dut.verify_and_shutdown()

    boot_dut = qemu_launcher(
        chip,
        image_path=flash_img,
        efuse_path=efuse_img,
        icount="shift=3",
    )
    boot_dut.expect_unity_test_output(timeout=25)
    assert len(boot_dut.testsuite.testcases) == 2


def _find_partition_offset(partition_table_bin: Path, label: str) -> int:
    data = partition_table_bin.read_bytes()
    for off in range(0, len(data), 32):
        entry = data[off : off + 32]
        if len(entry) < 32 or entry[:2] != b"\xaa\x50":
            continue
        _magic, _ptype, _subtype, p_offset, _p_size, raw_label, _flags = struct.unpack(
            "<2sBBII16sI", entry
        )
        name = raw_label.split(b"\x00", 1)[0].decode("ascii", errors="ignore")
        if name == label:
            return p_offset
    raise AssertionError(f"Partition {label!r} not found in {partition_table_bin}")


def test_ota_switch(chip, build_custom_firmware_app, qemu_launcher, tmp_path: Path):
    fw_factory = build_custom_firmware_app("ota_switch.c")
    fw_ota = build_custom_firmware_app(
        "ota_switch.c",
        extra_config=(
            "CONFIG_COMPILER_OPTIMIZATION_PERF=n",
            "CONFIG_COMPILER_OPTIMIZATION_SIZE=y",
            'CONFIG_APP_PROJECT_VER="ota-v2"',
        ),
        variant="ota0",
    )

    flash_files = fw_factory.flash_files()
    pt_bin = next(
        p for p in flash_files.values() if p.name == "partition-table.bin"
    )
    ota1_offset = _find_partition_offset(pt_bin, "ota_1")

    segments = list(flash_files.items())
    segments.append((ota1_offset, fw_ota.app_bin("ota_switch")))

    flash_img = tmp_path / f"{chip.name}_ota_switch.bin"
    merge_raw_binaries(flash_img, 4 * 1024 * 1024, segments)

    dut = qemu_launcher(
        chip,
        image_path=flash_img,
        use_default_efuse=True,
        extra_args=("-action", "reboot=reset"),
    )
    dut.expect_exact("OTA_SWITCH_REBOOTING", timeout=30)
    dut.expect_unity_test_output(timeout=30)
    assert len(dut.testsuite.testcases) == 1


@pytest.mark.requires("SOC_USB_SERIAL_JTAG_SUPPORTED == 1")
def test_usj_primary_console(chip, run_custom_firmware):
    dut = run_custom_firmware(
        "usj_primary_console.c",
        serial_mode="null",
        extra_args=(
            "-chardev",
            "stdio,id=usj",
            "-global",
            "driver=misc.esp.usb_serial_jtag,property=chardev,value=usj",
        ),
    )
    dut.expect_exact("USJ_PRIMARY_RX_READY", timeout=60)
    dut.write("PING_USJ")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2
    dut.verify_and_shutdown()
    log = Path(dut.qemu._logfile).read_text(encoding="utf-8", errors="replace")
    assert f"USJ_PRIMARY_TX_OK target={chip.name}" in log
    assert "USJ_BURST_TX:" + "X" * 80 in log
