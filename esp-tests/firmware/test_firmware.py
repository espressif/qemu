"""Firmware smoke tests exercising the cmakev2 multi-binary build and strict QEMU harness."""

from __future__ import annotations

from pathlib import Path

import pytest

from harness.capabilities import eval_requires
from harness.local_server import LocalHttpServer

TESTS_DIR = Path(__file__).resolve().parent / "tests"


def test_boot_smoke(chip, run_firmware):
    dut = run_firmware("boot_smoke")
    dut.expect_exact(f"BOOT_SMOKE target={chip.name}", timeout=60)
    dut.expect_exact("BOOT_SMOKE_PASS", timeout=30)
    dut.verify_and_shutdown()
    log = Path(dut.qemu._logfile).read_text(encoding="utf-8", errors="replace")
    assert "o_code calibration fail" not in log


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


@pytest.mark.requires("SOC_USB_SERIAL_JTAG_SUPPORTED == 1")
def test_usj_secondary_console(chip, run_firmware):
    dut = run_firmware("usj_console")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 1


def test_uart_rx_tout(chip, run_firmware):
    dut = run_firmware("uart_rx_tout")
    dut.expect_exact("UART_RX_TOUT_READY", timeout=60)
    dut.write("PING")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 1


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


@pytest.mark.requires("SOC_GPSPI_SUPPORTED == 1 and SOC_GDMA_SUPPORTED == 1")
def test_gpspi_smoke(chip, run_firmware, tmp_path: Path):
    size = 4 * 1024 * 1024
    spi2_img = tmp_path / f"{chip.name}_spi2.bin"
    data = bytearray(b"\xff" * size)
    for i in range(40 * 1024):
        data[i] = (i * 37 + 0x11) & 0xFF
    spi2_img.write_bytes(data)

    extra_args: list[str] = [
        "-drive", f"id=gpspi2,file={spi2_img},if=none,format=raw",
        "-device", "gd25q32,bus=spi2,cs=0,drive=gpspi2",
    ]
    if eval_requires("SOC_SPI_PERIPH_NUM > 2", chip.name):
        spi3_img = tmp_path / f"{chip.name}_spi3.bin"
        spi3_img.write_bytes(b"\xff" * size)
        extra_args.extend([
            "-drive", f"id=gpspi3,file={spi3_img},if=none,format=raw",
            "-device", "gd25q32,bus=spi3,cs=0,drive=gpspi3",
        ])

    dut = run_firmware("gpspi_smoke", extra_args=tuple(extra_args))
    dut.expect_unity_test_output(timeout=90)
    assert len(dut.testsuite.testcases) == 1


@pytest.mark.parametrize("flash_size_mb", [2, 4], ids=["2MB", "4MB"])
def test_partition_ops(chip, run_firmware, flash_size_mb: int):
    dut = run_firmware("partition_ops", flash_size=f"{flash_size_mb}MB")
    dut.expect_exact(f"PARTITION_OPS_FLASH_SIZE_MB={flash_size_mb}", timeout=60)
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 2


def test_crypto_kat(chip, run_firmware):
    dut = run_firmware("crypto_kat")
    dut.expect_unity_test_output(timeout=90)
    assert len(dut.testsuite.testcases) == 3


@pytest.mark.requires("QEMU_OPENETH == 1")
@pytest.mark.no_icount
def test_openeth_http_https(chip, run_firmware):
    with LocalHttpServer(use_tls=False) as http_srv, LocalHttpServer(use_tls=True) as https_srv:
        assert https_srv.cert_pem is not None
        dut = run_firmware(
            "openeth_http",
            extra_args=("-nic", "user,model=open_eth"),
        )
        dut.expect_exact("OPENETH_READY", timeout=60)

        def _send_line(line: str) -> None:
            dut.write(line)
            dut.expect_exact("ACK", timeout=10)

        _send_line(f"HTTP {http_srv.port}")
        _send_line(f"HTTPS {https_srv.port}")
        _send_line("CERT_BEGIN")
        for line in https_srv.cert_pem.decode("ascii").splitlines():
            _send_line(line)
        _send_line("CERT_END")
        dut.write("GO")

        dut.expect_unity_test_output(timeout=90)
        assert len(dut.testsuite.testcases) == 2


@pytest.mark.requires('SOC_SIMD_INSTRUCTION_SUPPORTED == 1 and QEMU_ARCH == "xtensa"')
def test_esp32s3_tie(chip, run_firmware):
    dut = run_firmware("esp32s3_tie")
    dut.expect_exact("++++++++++++++++++++++++++++++++++++++++", timeout=60)
    dut.expect_exact("++++++++++++++++++++++++++++++++++++++++", timeout=90)
    dut.verify_and_shutdown()

    expected = (TESTS_DIR / "esp32s3_tie_expected.txt").read_text(encoding="utf-8")
    actual = Path(dut.qemu._logfile).read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")
    assert expected in actual


@pytest.mark.requires('SOC_SIMD_INSTRUCTION_SUPPORTED == 1 and QEMU_ARCH == "xtensa"')
def test_esp32s3_tie_bounds(chip, run_firmware):
    dut = run_firmware("esp32s3_tie_bounds")
    dut.expect_unity_test_output(timeout=60)
    assert len(dut.testsuite.testcases) == 10
