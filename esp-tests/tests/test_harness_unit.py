"""Unit tests for the esp-tests harness: schemas, capabilities, gaps, and strict checks."""

from __future__ import annotations

import json
import os
import re
import socket
import stat
import subprocess
import sys
import threading
from pathlib import Path
from types import SimpleNamespace

import pytest
from pytest_embedded.app import App
from pytest_embedded.log import MessageQueue
from pytest_embedded.unity import TestCase as UnityTestCase
from pytest_embedded.utils import Meta
from pytest_embedded_idf.unity_tester import UnittestMenuCase

from harness.capabilities import eval_requires, filter_targets
from harness.chips import ChipConfig, GapEntry, load_chips
from harness.firmware_builder import (
    merge_app_flash_image,
    merge_raw_binaries,
    parse_build_file_frontmatter,
)
from harness.local_server import HELLO_BODY, LARGE_BODY, LocalHttpServer
from harness.plugin import select_targets, validate_requires_expression
from harness.qemu_runner import StrictQemu, StrictQemuDut


def _write_synthetic_chips(root: Path) -> dict[str, ChipConfig]:
    """Create a self-contained synthetic chips/ tree for unit tests."""
    alpha_dir = root / "chip_alpha"
    (alpha_dir / "gaps").mkdir(parents=True)
    (alpha_dir / "chip.toml").write_text(
        """
[chip]
name = "chip_alpha"
arch = "xtensa"
cores = 2
bootloader_addr = 0x1000
strap_mode = 0x0f
rev = "1.0"
rom_greeting = "ROM-ALPHA"
rom_rstboot = "BOOT-ALPHA"
esptool_chip_info = "ALPHA"

[efuse]
hex = "01020304"

[capabilities]
QEMU_OPENETH = 1
QEMU_REPLAY = 0
""",
        encoding="utf-8",
    )
    (alpha_dir / "gaps" / "crypto.toml").write_text(
        """
[[xfail]]
test = "test_aes_*"
reason = "synthetic AES gap"
""",
        encoding="utf-8",
    )

    beta_dir = root / "chip_beta"
    beta_dir.mkdir(parents=True)
    (beta_dir / "chip.toml").write_text(
        """
[chip]
name = "chip_beta"
arch = "riscv32"
cores = 1
bootloader_addr = 0x0
strap_mode = 0x02
rev = "0.1"
rom_greeting = "ROM-BETA"
rom_rstboot = "BOOT-BETA"
esptool_chip_info = "BETA"

[efuse]
base_reg = 0x2c
size = 64
regs = { "0x30" = 0x11223344 }

[capabilities]
QEMU_OPENETH = 0
QEMU_REPLAY = 1
""",
        encoding="utf-8",
    )

    gamma_dir = root / "chip_gamma"
    gamma_dir.mkdir(parents=True)
    (gamma_dir / "chip.toml").write_text(
        """
[chip]
name = "chip_gamma"
arch = "riscv32"
cores = 1
bootloader_addr = 0x0
strap_mode = 0x02
rev = "0.2"
rom_greeting = "ROM-GAMMA"
rom_rstboot = "BOOT-GAMMA"
esptool_chip_info = "GAMMA"

[efuse]
base_reg = 0x2c
size = 64
regs = {}

[capabilities]
QEMU_OPENETH = 1
QEMU_REPLAY = 1
""",
        encoding="utf-8",
    )

    return load_chips(root)


class _FakeQemu:
    """Minimal StrictQemu stand-in for deterministic unit testing of StrictQemuDut."""

    def __init__(
        self,
        *,
        target: str = "chip_beta",
        shutdown_errors: list[str] | None = None,
        logfile: Path | None = None,
        write_on_shutdown: str | None = None,
    ):
        self.chip = SimpleNamespace(name=target)
        self._shutdown_errors = list(shutdown_errors or [])
        self._logfile = str(logfile) if logfile else None
        self._write_on_shutdown = write_on_shutdown
        self.shutdown_called = False
        self.terminated = False

    def _hard_reset(self) -> None:
        pass

    def shutdown_and_check(self, **_kwargs) -> list[str]:
        self.shutdown_called = True
        if self._logfile and self._write_on_shutdown is not None:
            with open(self._logfile, "a", encoding="utf-8") as f:
                f.write(self._write_on_shutdown)
        return list(self._shutdown_errors)

    def terminate(self) -> None:
        self.terminated = True


class _FakePexpect:
    def __init__(self, before: bytes = b"", match=None):
        self.before = before
        self.match = match
        self.buffer = b""
        self.buffer_debug_str = ""

    def expect(self, pattern, **_kwargs):
        m = pattern.search(self.before)
        if m is None:
            raise AssertionError("pattern not found")
        self.match = m
        self.before = self.before[: m.start()]
        return 0

    def terminate(self) -> None:
        pass


def _make_dut(
    tmp_path: Path,
    *,
    log_text: str = "",
    raw_qemu_log_text: str | None = None,
    write_on_shutdown: str | None = None,
    pexpect_bytes: bytes = b"",
    shutdown_errors: list[str] | None = None,
    allow_panic: bool = False,
    allow_ignored_unity: bool = False,
) -> StrictQemuDut:
    logfile = tmp_path / "dut.log"
    logfile.write_text(log_text, encoding="utf-8")
    raw_logfile = tmp_path / "qemu-raw.log"
    raw_logfile.write_text(
        log_text if raw_qemu_log_text is None else raw_qemu_log_text,
        encoding="utf-8",
    )
    pexpect_fr = logfile.open("rb")
    meta = Meta(str(tmp_path), {}, {}, ".log")
    fake_qemu = _FakeQemu(
        shutdown_errors=shutdown_errors,
        logfile=raw_logfile,
        write_on_shutdown=write_on_shutdown,
    )
    fake_pexpect = _FakePexpect(before=pexpect_bytes)
    return StrictQemuDut(
        qemu=fake_qemu,  # type: ignore[arg-type]
        pexpect_proc=fake_pexpect,  # type: ignore[arg-type]
        msg_queue=MessageQueue(),
        app=App(app_path=str(tmp_path)),
        pexpect_logfile=str(logfile),
        test_case_name="unit_test",
        meta=meta,
        listener=None,
        pexpect_fr=pexpect_fr,
        allow_panic=allow_panic,
        allow_ignored_unity=allow_ignored_unity,
    )


def test_real_chip_configs_satisfy_schema_invariants():
    chips = load_chips()
    assert len(chips) > 0
    for name, cfg in chips.items():
        assert cfg.name == name
        assert cfg.arch in ("xtensa", "riscv32")
        assert cfg.qemu_binary == f"qemu-system-{cfg.arch}"
        assert cfg.cores >= 1
        assert len(cfg.efuse_bytes()) > 0
        assert cfg.capabilities["QEMU_ARCH"] == cfg.arch
        assert "QEMU_OPENETH" in cfg.capabilities
        assert "QEMU_REPLAY" in cfg.capabilities
        assert "QEMU_EMAC" in cfg.capabilities
        assert "QEMU_SDMMC" in cfg.capabilities
        assert "QEMU_HWLP" in cfg.capabilities
        assert "QEMU_PIE" in cfg.capabilities
        for gap in cfg.gaps:
            assert gap.area
            assert gap.test
            assert gap.reason


def test_synthetic_chips_loading_and_capabilities(tmp_path: Path):
    chips = _write_synthetic_chips(tmp_path)
    assert set(chips.keys()) == {"chip_alpha", "chip_beta", "chip_gamma"}

    assert chips["chip_alpha"].qemu_binary == "qemu-system-xtensa"
    assert chips["chip_alpha"].efuse_bytes() == bytes.fromhex("01020304")
    assert chips["chip_beta"].qemu_binary == "qemu-system-riscv32"
    beta_efuse = chips["chip_beta"].efuse_bytes()
    assert len(beta_efuse) == 64
    assert beta_efuse[4:8] == (0x11223344).to_bytes(4, "little")

    names = sorted(chips.keys())
    assert filter_targets(names, ["QEMU_OPENETH == 1"], chips=chips) == [
        "chip_alpha",
        "chip_gamma",
    ]
    assert filter_targets(names, ["QEMU_REPLAY == 1"], chips=chips) == [
        "chip_beta",
        "chip_gamma",
    ]
    assert filter_targets(names, ['QEMU_ARCH == "xtensa"'], chips=chips) == [
        "chip_alpha",
    ]


@pytest.mark.skipif(not os.environ.get("IDF_PATH"), reason="IDF_PATH not set")
def test_soc_capabilities_match_chip_metadata():
    chips = load_chips()
    for name, cfg in chips.items():
        is_multicore = eval_requires("SOC_CPU_CORES_NUM > 1", name, chips=chips)
        assert is_multicore == (cfg.cores > 1)


def test_requires_typo_raises_usage_error(tmp_path: Path):
    chips = _write_synthetic_chips(tmp_path)
    validate_requires_expression("QEMU_OPENETH == 1", chips, owner="test_ok")

    with pytest.raises(pytest.UsageError, match="matched 0 chips"):
        validate_requires_expression("QEMU_OPEN_ETH == 1", chips, owner="test_typo")

    if os.environ.get("IDF_PATH"):
        real_chips = load_chips()
        with pytest.raises(pytest.UsageError, match="matched 0 chips"):
            validate_requires_expression(
                "SOC_SPRIAM_SUPPORTED == 1", real_chips, owner="test_soc_typo"
            )


def test_select_targets_arch_and_sharding(tmp_path: Path):
    chips = _write_synthetic_chips(tmp_path)

    assert select_targets(chips, arch="xtensa") == ["chip_alpha"]
    assert select_targets(chips, arch="riscv32") == ["chip_beta", "chip_gamma"]

    shard1 = select_targets(chips, arch="riscv32", shard="1/2")
    shard2 = select_targets(chips, arch="riscv32", shard="2/2")
    assert shard1 + shard2 == ["chip_beta", "chip_gamma"]
    assert set(shard1).isdisjoint(shard2)

    with pytest.raises(pytest.UsageError, match="Unknown --esp-arch"):
        select_targets(chips, arch="arm")
    with pytest.raises(pytest.UsageError, match="Invalid --esp-shard"):
        select_targets(chips, shard="3/2")


def test_synthetic_gaps_matching(tmp_path: Path):
    chips = _write_synthetic_chips(tmp_path)
    gap = chips["chip_alpha"].find_gap(["test_aes_cbc"])
    assert gap is not None
    assert gap.area == "crypto"
    assert gap.reason == "synthetic AES gap"
    assert chips["chip_beta"].find_gap(["test_aes_cbc"]) is None

    exact_gap = GapEntry(area="spi", test="test_spi_qio", reason="wip")
    assert exact_gap.matches(["test_spi_qio"])
    assert not exact_gap.matches(["test_spi_dio"])


@pytest.mark.parametrize(
    "panic_line",
    [
        "Guru Meditation Error: Core  0 panic'ed (LoadProhibited).",
        "abort() was called at PC 0x400d1234 on core 0",
        "assert failed: app_main boot_smoke.c:20 (0)",
        "ESP_ERROR_CHECK failed: esp_err_t 0x101",
        "E (5000) task_wdt: Task watchdog got triggered.",
    ],
)
def test_guest_panic_fails_unless_allowed(tmp_path: Path, panic_line: str):
    dut = _make_dut(tmp_path, log_text=f"I (10) main: boot\n{panic_line}\n")
    with pytest.raises(AssertionError, match="Guest panic detected"):
        dut.verify_and_shutdown()

    allowed = _make_dut(tmp_path, log_text=f"{panic_line}\n", allow_panic=True)
    allowed.verify_and_shutdown()


def test_verify_shuts_down_before_scanning_raw_qemu_stdout(tmp_path: Path):
    # Panic appears in raw QEMU stdout only as QEMU flushes/exits; dut.logfile stays clean.
    dut = _make_dut(
        tmp_path,
        log_text="BOOT_SMOKE_PASS\n",
        raw_qemu_log_text="BOOT_SMOKE_PASS\n",
        write_on_shutdown="Guru Meditation Error: Core  0 panic'ed (StoreProhibited).\n",
    )
    with pytest.raises(AssertionError, match="Guest panic detected"):
        dut.verify_and_shutdown()
    assert dut.qemu.shutdown_called is True


def test_verify_preserves_diagnostics_when_test_already_failed(tmp_path: Path, caplog):
    dut = _make_dut(
        tmp_path,
        log_text="Guru Meditation Error: Core  0 panic'ed (LoadProhibited).\n",
        shutdown_errors=["QEMU exited prematurely before QMP quit (returncode=-11)"],
    )
    with caplog.at_level("ERROR"):
        diag = dut.verify_and_shutdown(test_failed=True)
    combined = "\n".join(diag)
    assert "exited prematurely" in combined
    assert "Guest panic detected" in combined
    assert "Harness strict diagnostics after test failure" in caplog.text


def test_unity_pre_run_failure_becomes_fail_not_ignore(tmp_path: Path):
    dut = _make_dut(tmp_path)
    case = UnittestMenuCase(
        index=1,
        name="broken_case",
        type="normal",
        keywords=[],
        groups=[],
        attributes={},
        subcases=[],
    )
    dut._analyze_test_case_result(case, RuntimeError("write failed"))

    assert len(dut.testsuite.testcases) == 1
    assert dut.testsuite.testcases[0].result == "FAIL"
    with pytest.raises(AssertionError, match="Unity test failures"):
        dut.verify_and_shutdown()


def test_unity_ignored_case_fails_unless_allowed(tmp_path: Path):
    dut = _make_dut(tmp_path)
    dut.testsuite.testcases.append(UnityTestCase(name="ignored_case", result="IGNORE"))
    with pytest.raises(AssertionError, match="Unity ignored test cases"):
        dut.verify_and_shutdown()

    allowed = _make_dut(tmp_path, allow_ignored_unity=True)
    allowed.testsuite.testcases.append(UnityTestCase(name="ignored_case", result="IGNORE"))
    allowed.verify_and_shutdown()


def test_unity_zero_test_cases_fails(tmp_path: Path):
    summary = b"-----------------------\n0 Tests 0 Failures 0 Ignored \nOK\n"
    dut = _make_dut(tmp_path, pexpect_bytes=summary)
    dut.expect_unity_test_output(timeout=5)
    with pytest.raises(AssertionError, match="0 test cases"):
        dut.verify_and_shutdown()


def test_strict_qemu_rejects_unexpected_stderr_and_nonzero_exit(tmp_path: Path):
    stderr_file = tmp_path / "qemu.err"
    stderr_file.write_text(
        "Adding SPI flash device\n"
        "qemu-system-riscv32: unexpected warning on stderr\n",
        encoding="utf-8",
    )

    proc = subprocess.Popen([sys.executable, "-c", "import sys; sys.exit(2)"])
    proc.wait(timeout=5)

    fake = StrictQemu.__new__(StrictQemu)
    fake._shutdown_done = False
    fake._p = None
    fake.stdin = None
    fake._fw = open(tmp_path / "out.log", "w", encoding="utf-8")
    fake._stderr_fw = open(tmp_path / "dummy.err", "w", encoding="utf-8")
    fake.stderr_logfile = str(stderr_file)
    fake.returncode = proc.returncode
    fake.poll = proc.poll  # type: ignore[method-assign]

    errors = fake.shutdown_and_check()
    combined = "\n".join(errors)
    assert "exited prematurely" in combined
    assert "unexpected status 2" in combined
    assert "unexpected warning on stderr" in combined

    assert fake.unexpected_stderr_lines(
        allow_patterns=(re.compile(r"unexpected warning"),)
    ) == []


def test_qmp_execute_cmd_times_out_on_stalled_server():
    stop_event = threading.Event()
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.bind(("127.0.0.1", 0))
    srv.listen(1)
    port = srv.getsockname()[1]

    def _accept_and_stall():
        conn, _ = srv.accept()
        stop_event.wait(timeout=5.0)
        conn.close()
        srv.close()

    t = threading.Thread(target=_accept_and_stall, daemon=True)
    t.start()
    try:
        fake = StrictQemu.__new__(StrictQemu)
        fake.qmp_addr = "127.0.0.1"
        fake.qmp_port = port
        with pytest.raises(TimeoutError):
            fake.qmp_execute_cmd("quit", timeout=0.2)
    finally:
        stop_event.set()
        t.join(timeout=2.0)


def test_merge_app_flash_image_strips_conflicting_flash_size_args(tmp_path: Path, monkeypatch):
    chips = _write_synthetic_chips(tmp_path / "chips")
    chip = chips["chip_beta"]

    build_dir = tmp_path / "build"
    build_dir.mkdir()
    (build_dir / "bootloader.bin").write_bytes(b"\x00")
    (build_dir / "pt.bin").write_bytes(b"\x00")
    app_bin = build_dir / "custom_app.bin"
    app_bin.write_bytes(b"\x00")
    (build_dir / "flasher_args.json").write_text(
        json.dumps(
            {
                "write_flash_args": [
                    "--flash-mode",
                    "dio",
                    "--flash-size",
                    "2MB",
                    "--flash_size=2MB",
                    "-fs",
                    "2MB",
                    "--encrypt",
                    "--flash-freq",
                    "80m",
                ],
                "flash_settings": {"flash_size": "2MB"},
                "flash_files": {
                    "0x0": "bootloader.bin",
                    "0x8000": "pt.bin",
                    "0x10000": "default_app.bin",
                },
                "app": {"offset": "0x10000", "file": "default_app.bin"},
            }
        ),
        encoding="utf-8",
    )

    captured: list[list[str]] = []

    def _fake_run(cmd, **_kwargs):
        captured.append(list(cmd))
        return SimpleNamespace(returncode=0, stdout="", stderr="")

    monkeypatch.setattr("harness.firmware_builder.subprocess.run", _fake_run)
    out_img = tmp_path / "out.bin"
    merge_app_flash_image(chip, build_dir, app_bin, out_img, flash_size="4MB")

    assert len(captured) == 1
    cmd = captured[0]
    assert "--encrypt" not in cmd
    assert "2MB" not in cmd
    assert cmd.count("--flash-size") == 1
    assert cmd[cmd.index("--flash-size") + 1] == "4MB"
    assert str(app_bin) in cmd
    assert "default_app.bin" not in " ".join(cmd)


def test_parse_build_file_frontmatter_and_merge_raw_binaries(tmp_path: Path):
    src = tmp_path / "sample.c"
    src.write_text(
        """/*
idf-build-file:
  config:
    - CONFIG_ESPTOOLPY_FLASHMODE_QIO=y
    - CONFIG_PARTITION_TABLE_OFFSET=0xD000
  dependencies:
    - unity
    - spi_flash
  compile_options:
    - -Wall
*/
void app_main(void) {}
""",
        encoding="utf-8",
    )
    fm = parse_build_file_frontmatter(src)
    assert fm["config"] == [
        "CONFIG_ESPTOOLPY_FLASHMODE_QIO=y",
        "CONFIG_PARTITION_TABLE_OFFSET=0xD000",
    ]
    assert fm["dependencies"] == ["unity", "spi_flash"]
    assert fm["compile_options"] == ["-Wall"]

    seg1 = tmp_path / "seg1.bin"
    seg2 = tmp_path / "seg2.bin"
    seg1.write_bytes(b"ABCD")
    seg2.write_bytes(b"WXYZ")
    img = merge_raw_binaries(tmp_path / "img.bin", 64, [(0x0, seg1), (0x20, seg2)])
    data = img.read_bytes()
    assert len(data) == 64
    assert data[0:4] == b"ABCD"
    assert data[4:0x20] == b"\xff" * 0x1C
    assert data[0x20:0x24] == b"WXYZ"


def test_local_http_and_https_servers(tmp_path: Path):
    import ssl
    import urllib.request

    with LocalHttpServer(use_tls=False) as srv:
        with urllib.request.urlopen(f"http://127.0.0.1:{srv.port}/hello", timeout=5) as resp:
            assert resp.status == 200
            assert resp.read() == HELLO_BODY
        with urllib.request.urlopen(f"http://127.0.0.1:{srv.port}/large", timeout=5) as resp:
            assert resp.status == 200
            assert resp.read() == LARGE_BODY
        req = urllib.request.Request(
            f"http://127.0.0.1:{srv.port}/echo",
            data=b"ping-12345",
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=5) as resp:
            assert resp.status == 200
            assert resp.read() == b"ping-12345"

    with LocalHttpServer(use_tls=True) as tls_srv:
        assert tls_srv.cert_pem is not None
        ca_path = tmp_path / "ca.pem"
        ca_path.write_bytes(tls_srv.cert_pem)
        ctx = ssl.create_default_context(cafile=str(ca_path))
        with urllib.request.urlopen(
            f"https://127.0.0.1:{tls_srv.port}/hello", context=ctx, timeout=5
        ) as resp:
            assert resp.status == 200
            assert resp.read() == HELLO_BODY


def _write_fake_qemu_script(path: Path, body: str) -> Path:
    path.write_text(f"#!{sys.executable}\n{body}", encoding="utf-8")
    path.chmod(path.stat().st_mode | stat.S_IXUSR)
    return path


def test_qemu_launcher_survives_poisoned_stdout_lock(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
    qemu_launcher,
    _stdout_lock,
):
    chips = _write_synthetic_chips(tmp_path / "chips")
    chip = chips["chip_beta"]
    fake_qemu = _write_fake_qemu_script(
        tmp_path / "fake_qemu_chunks.py",
        (
            "import sys\n"
            "sys.stdout.write('CHUNK_1\\n')\n"
            "sys.stdout.flush()\n"
            "sys.stdin.readline()\n"
            "sys.stdout.write('CHUNK_2\\n')\n"
            "sys.stdout.flush()\n"
        ),
    )
    monkeypatch.setattr(
        "harness.qemu_runner.resolve_qemu_binary",
        lambda *_a, **_kw: str(fake_qemu),
    )

    # Simulate a session-scoped _stdout_lock poisoned by a SIGTERM'd listener.
    assert _stdout_lock.acquire(block=False)
    try:
        dut = qemu_launcher(chip, expect_exit=True)
        dut.expect_exact("CHUNK_1", timeout=5)
        dut.write("go")
        dut.expect_exact("CHUNK_2", timeout=3)
        dut.qemu.wait(timeout=5)
    finally:
        _stdout_lock.release()


def test_terminated_flooding_listener_does_not_deadlock_next_dut(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
    qemu_launcher,
):
    chips = _write_synthetic_chips(tmp_path / "chips")
    chip = chips["chip_beta"]
    flood_qemu = _write_fake_qemu_script(
        tmp_path / "fake_qemu_flood.py",
        (
            "import sys\n"
            "sys.stdout.write('FLOOD_START\\n')\n"
            "sys.stdout.flush()\n"
            "for i in range(4000):\n"
            "    sys.stdout.write(f'invalid header: {i:08x}\\n')\n"
            "    if i % 4 == 0:\n"
            "        sys.stdout.flush()\n"
            "sys.stdout.flush()\n"
        ),
    )
    next_qemu = _write_fake_qemu_script(
        tmp_path / "fake_qemu_next.py",
        (
            "import sys\n"
            "sys.stdout.write('NEXT_CHUNK_1\\n')\n"
            "sys.stdout.flush()\n"
            "sys.stdin.readline()\n"
            "sys.stdout.write('NEXT_CHUNK_2\\n')\n"
            "sys.stdout.flush()\n"
        ),
    )

    bins = iter([str(flood_qemu), str(next_qemu)])
    monkeypatch.setattr(
        "harness.qemu_runner.resolve_qemu_binary", lambda *_a, **_kw: next(bins)
    )

    dut1 = qemu_launcher(chip, expect_exit=True)
    dut1.expect_exact("FLOOD_START", timeout=5)
    dut1.qemu.wait(timeout=5)
    dut1.close()

    dut2 = qemu_launcher(chip, expect_exit=True)
    dut2.expect_exact("NEXT_CHUNK_1", timeout=5)
    dut2.write("go")
    dut2.expect_exact("NEXT_CHUNK_2", timeout=5)
    dut2.qemu.wait(timeout=5)
