"""Strict QEMU subprocess, DUT, and Unity test runner built on pytest-embedded."""

from __future__ import annotations

import asyncio
import logging
import os
import re
import shutil
import socket
import subprocess
import time
import typing as t
import uuid
from pathlib import Path

from pytest_embedded.app import App
from pytest_embedded.dut_factory import _listener_gn, _pexpect_fr_gn, pexpect_proc_fn
from pytest_embedded.log import DuplicateStdoutPopen, MessageQueue, PexpectProcess
from pytest_embedded.unity import UNITY_SUMMARY_LINE_REGEX
from pytest_embedded.utils import Meta, remove_asci_color_code, to_bytes, to_str
from pytest_embedded_idf.unity_tester import IdfUnityDutMixin
from pytest_embedded_qemu.dut import QemuDut
from pytest_embedded_qemu.qemu import Qemu
from qemu.qmp import QMPClient

from .chips import ChipConfig

DEFAULT_ICOUNT = "shift=3"

DEFAULT_PANIC_PATTERNS: tuple[re.Pattern[str], ...] = (
    re.compile(r"Guru Meditation Error:"),
    re.compile(r"Core\s+\d+\s+panic'ed"),
    re.compile(r"abort\(\) was called at PC"),
    re.compile(r"assert failed:"),
    re.compile(r"ESP_ERROR_CHECK failed:"),
    re.compile(r"Task watchdog got triggered"),
    re.compile(r"Interrupt wdt timeout"),
    re.compile(r"Stack canary watchpoint triggered"),
    re.compile(r"Backtrace:0x[0-9a-fA-F]+"),
)

# QEMU ESP machine startup logs these single informational lines via qemu_log().
DEFAULT_ALLOWED_STDERR_PATTERNS: tuple[re.Pattern[str], ...] = (
    re.compile(r"^Adding SPI flash device$"),
    re.compile(r"^Not initializing SPI Flash$"),
)


def alloc_tcp_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def wait_for_tcp_port(port: int, *, host: str = "127.0.0.1", timeout: float = 15.0) -> None:
    """Wait until a local TCP server port accepts connections."""
    deadline = time.monotonic() + timeout
    last_err: OSError | None = None
    while time.monotonic() < deadline:
        try:
            with socket.create_connection((host, port), timeout=0.5):
                return
        except OSError as exc:
            last_err = exc
            time.sleep(0.05)
    raise TimeoutError(f"Timed out waiting for {host}:{port} ({last_err})")


def resolve_qemu_binary(chip: ChipConfig, qemu_bin_dir: Path | None = None) -> str:
    if qemu_bin_dir is not None:
        candidate = qemu_bin_dir / chip.qemu_binary
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    found = shutil.which(chip.qemu_binary)
    if found:
        return found
    raise FileNotFoundError(
        f"QEMU binary {chip.qemu_binary!r} not found in PATH"
        + (f" or {qemu_bin_dir}" if qemu_bin_dir else "")
    )


class StrictQemu(Qemu):
    """Qemu subclass that separates stderr from UART stdout and enforces clean QMP quit."""

    def __init__(
        self,
        *,
        chip: ChipConfig,
        msg_queue: MessageQueue,
        meta: Meta,
        qemu_prog_path: str,
        image_path: Path | None = None,
        efuse_path: Path | None = None,
        icount: str | None = DEFAULT_ICOUNT,
        extra_args: t.Sequence[str] = (),
        serial_mode: str = "stdio",
        app: App | None = None,
    ) -> None:
        self.chip = chip
        self.app = app
        self.qemu_prog_path = qemu_prog_path
        self.image_path = str(image_path) if image_path else None
        self.efuse_path = str(efuse_path) if efuse_path else None
        self.qmp_addr = "127.0.0.1"
        self.qmp_port = alloc_tcp_port()
        self._shutdown_done = False

        cmd: list[str] = [
            qemu_prog_path,
            "-display",
            "none",
            "-monitor",
            "none",
            "-no-reboot",
            "-machine",
            chip.name,
            "-qmp",
            f"tcp:{self.qmp_addr}:{self.qmp_port},server,wait=off",
            "-serial",
            serial_mode,
        ]
        if icount:
            cmd.extend(["-icount", icount])
        if image_path is not None:
            cmd.extend(["-drive", f"file={image_path},if=mtd,format=raw"])
        if efuse_path is not None:
            cmd.extend(
                [
                    "-drive",
                    f"file={efuse_path},if=none,format=raw,id=efuse",
                    "-global",
                    f"driver=nvram.{chip.name}.efuse,property=drive,value=efuse",
                ]
            )
        cmd.extend(extra_args)

        os.makedirs(meta.logdir, exist_ok=True)
        run_id = uuid.uuid4()
        self._logfile = os.path.join(meta.logdir, f"qemu-{run_id}{meta.logfile_extension}")
        self.stderr_logfile = os.path.join(meta.logdir, f"qemu-stderr-{run_id}.log")
        self._fw = open(self._logfile, "w", encoding="utf-8", errors="replace")
        self._stderr_fw = open(self.stderr_logfile, "w", encoding="utf-8", errors="replace")
        self._q = msg_queue
        self._cmd = cmd
        self._p = None

        logging.info("Executing %s", " ".join(cmd))
        # Bypass DuplicateStdoutPopen.__init__ so stderr goes to its own file instead of stdout.
        subprocess.Popen.__init__(
            self,
            cmd,
            bufsize=0,
            stdin=subprocess.PIPE,
            stdout=self._fw,
            stderr=self._stderr_fw,
        )

        if self.REDIRECT_CLS:
            self._p = self.REDIRECT_CLS(msg_queue, self._logfile)
            self._p.start()

    def qmp_execute_cmd(
        self,
        execute: str,
        arguments: dict[str, t.Any] | None = None,
        timeout: float = 10.0,
    ) -> t.Any:
        response = None

        async def _run() -> None:
            nonlocal response
            qmp = QMPClient()
            await qmp.connect((str(self.qmp_addr), int(self.qmp_port)))
            try:
                response = await qmp.execute(execute, arguments=arguments)
            finally:
                try:
                    await qmp.disconnect()
                except (EOFError, OSError):
                    pass

        asyncio.run(asyncio.wait_for(_run(), timeout=timeout))
        return response

    def qmp_quit(self, timeout: float = 10.0) -> None:
        """Ask QEMU to exit via QMP quit and wait for clean termination."""
        last_err: Exception | None = None
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.poll() is not None:
                return
            remaining = max(0.5, deadline - time.monotonic())
            try:
                self.qmp_execute_cmd("quit", timeout=remaining)
                break
            except (OSError, EOFError, TimeoutError, Exception) as exc:
                last_err = exc
                time.sleep(0.05)
        else:
            raise RuntimeError(f"QMP quit failed on {self.qmp_addr}:{self.qmp_port}: {last_err}")

        wait_remaining = max(0.5, deadline - time.monotonic())
        try:
            self.wait(timeout=wait_remaining)
        except subprocess.TimeoutExpired as exc:
            self.kill()
            self.wait(timeout=5.0)
            raise RuntimeError(f"QEMU did not exit within {timeout}s after QMP quit") from exc

    def read_stderr(self) -> str:
        if not self._stderr_fw.closed:
            self._stderr_fw.flush()
        try:
            return Path(self.stderr_logfile).read_text(encoding="utf-8", errors="replace")
        except OSError:
            return ""

    def unexpected_stderr_lines(self, allow_patterns: t.Sequence[re.Pattern[str]] = ()) -> list[str]:
        all_allowed = (*DEFAULT_ALLOWED_STDERR_PATTERNS, *allow_patterns)
        unexpected: list[str] = []
        for raw_line in self.read_stderr().splitlines():
            line = raw_line.strip()
            if not line:
                continue
            if any(pat.search(line) for pat in all_allowed):
                continue
            unexpected.append(line)
        return unexpected

    def shutdown_and_check(
        self,
        *,
        expect_exit: bool = False,
        allowed_exit_codes: t.Sequence[int] = (0,),
        allow_stderr: t.Sequence[re.Pattern[str]] = (),
        quit_timeout: float = 10.0,
    ) -> list[str]:
        """Stop QEMU cleanly via QMP quit and return any lifecycle or stderr errors."""
        if self._shutdown_done:
            return []
        self._shutdown_done = True

        errors: list[str] = []
        rc = self.poll()
        if rc is not None:
            if not expect_exit:
                errors.append(f"QEMU exited prematurely before QMP quit (returncode={rc})")
        else:
            try:
                self.qmp_quit(timeout=quit_timeout)
                rc = self.returncode
            except Exception as exc:
                errors.append(str(exc))
                if self.poll() is None:
                    self.kill()
                    self.wait(timeout=5.0)
                rc = self.returncode

        if rc is None or rc not in allowed_exit_codes:
            errors.append(
                f"QEMU exited with unexpected status {rc} (expected one of {list(allowed_exit_codes)})"
            )

        self.close()
        unexpected = self.unexpected_stderr_lines(allow_patterns=allow_stderr)
        if unexpected:
            errors.append("Unexpected QEMU stderr:\n" + "\n".join(f"  {line}" for line in unexpected))

        return errors

    def close(self) -> None:
        if self._p is not None and self._p.is_alive():
            self._p.terminate()
            self._p.join(timeout=2.0)
            if self._p.is_alive():
                self._p.kill()
                self._p.join(timeout=2.0)
        if self.stdin and not self.stdin.closed:
            try:
                self.stdin.close()
            except OSError:
                pass
        if not self._fw.closed:
            self._fw.close()
        if not self._stderr_fw.closed:
            self._stderr_fw.close()

    def terminate(self) -> None:
        if not self._shutdown_done:
            self._shutdown_done = True
            if self.poll() is None:
                try:
                    self.qmp_quit(timeout=5.0)
                except Exception:
                    if self.poll() is None:
                        super(DuplicateStdoutPopen, self).terminate()
                        try:
                            self.wait(timeout=5.0)
                        except subprocess.TimeoutExpired:
                            self.kill()
                            self.wait(timeout=5.0)
            self.close()


class StrictQemuDut(IdfUnityDutMixin, QemuDut):
    """QemuDut with strict Unity, guest-panic, QMP-quit, exit-status, and stderr checks."""

    def __init__(
        self,
        *,
        qemu: StrictQemu,
        pexpect_proc: PexpectProcess,
        msg_queue: MessageQueue,
        app: App,
        pexpect_logfile: str,
        test_case_name: str,
        meta: Meta,
        listener: t.Any,
        pexpect_fr: t.BinaryIO,
        allow_panic: bool = False,
        allow_stderr: t.Sequence[re.Pattern[str]] = (),
        allow_ignored_unity: bool = False,
        expect_exit: bool = False,
        allowed_exit_codes: t.Sequence[int] = (0,),
    ) -> None:
        self._listener = listener
        self._pexpect_fr = pexpect_fr
        self.allow_panic = allow_panic
        self.allow_stderr: list[re.Pattern[str]] = list(allow_stderr)
        self.allow_ignored_unity = allow_ignored_unity
        self.expect_exit = expect_exit
        self.allowed_exit_codes: tuple[int, ...] = tuple(allowed_exit_codes)
        self._unity_invoked = False
        self._unity_summaries: list[tuple[int, int, int]] = []
        self._verified = False
        self._closed = False

        super().__init__(
            qemu=qemu,
            pexpect_proc=pexpect_proc,
            msg_queue=msg_queue,
            app=app,
            pexpect_logfile=pexpect_logfile,
            test_case_name=test_case_name,
            meta=meta,
        )
        self.target = qemu.chip.name

    def _analyze_test_case_result(
        self,
        case,
        pre_run_failure: Exception | None,
        *,
        start_time: float = 0,
        timeout: float = 30,
    ) -> None:
        self._unity_invoked = True
        if pre_run_failure is not None:
            # Stock pytest-embedded marks pre_run_failure as IGNORE, which passes silently.
            attrs = {
                "name": case.name,
                "result": "FAIL",
                "message": f"Pre-run failure before test execution: {pre_run_failure}",
                "time": 0,
                "app_path": self.app.app_path,
            }
            self._add_test_case_to_suite(attrs)
            return
        super()._analyze_test_case_result(
            case, pre_run_failure, start_time=start_time, timeout=timeout
        )

    def expect_unity_test_output(
        self,
        remove_asci_escape_code: bool = True,
        timeout: float = 60,
        extra_before: t.AnyStr | None = None,
    ) -> None:
        self._unity_invoked = True
        match = self.expect(UNITY_SUMMARY_LINE_REGEX, timeout=timeout)
        n_tests = int(match.group(1))
        n_failures = int(match.group(2))
        n_ignored = int(match.group(3))
        self._unity_summaries.append((n_tests, n_failures, n_ignored))

        if extra_before:
            log = to_bytes(extra_before) + self.pexpect_proc.before
        else:
            log = self.pexpect_proc.before

        if remove_asci_escape_code:
            log = remove_asci_color_code(log)

        if n_tests > 0:
            self.testsuite.add_unity_test_cases(
                log,
                additional_attrs={"app_path": self.app.app_path},
            )

    def check_guest_panics(self) -> list[str]:
        if self.allow_panic:
            return []
        # Scan raw QEMU stdout (flushed on QEMU shutdown) so listener lag cannot hide panics.
        log_path = getattr(self.qemu, "_logfile", None) or self.logfile
        try:
            content = remove_asci_color_code(
                Path(log_path).read_text(encoding="utf-8", errors="replace")
            )
        except OSError:
            return []

        for line in content.splitlines():
            for pat in DEFAULT_PANIC_PATTERNS:
                if pat.search(line):
                    return [f"Guest panic detected ({pat.pattern}): {line.strip()}"]
        return []

    def check_unity_results(self) -> list[str]:
        errors: list[str] = []
        failed = [c for c in self.testsuite.testcases if c.result == "FAIL"]
        ignored = [c for c in self.testsuite.testcases if c.result == "IGNORE"]

        if failed:
            names = ", ".join(c.name for c in failed)
            errors.append(f"Unity test failures ({len(failed)}): {names}")

        if ignored and not self.allow_ignored_unity:
            names = ", ".join(c.name for c in ignored)
            errors.append(f"Unity ignored test cases ({len(ignored)}): {names}")

        if self._unity_invoked:
            total_summary_tests = sum(t_cnt for t_cnt, _, _ in self._unity_summaries)
            total_summary_failures = sum(f_cnt for _, f_cnt, _ in self._unity_summaries)
            total_summary_ignored = sum(i_cnt for _, _, i_cnt in self._unity_summaries)

            if self._unity_summaries and total_summary_failures > 0 and not failed:
                errors.append(f"Unity summary reported {total_summary_failures} failure(s)")
            if self._unity_summaries and total_summary_ignored > 0 and not self.allow_ignored_unity and not ignored:
                errors.append(f"Unity summary reported {total_summary_ignored} ignored case(s)")
            if len(self.testsuite.testcases) == 0 or (
                self._unity_summaries and total_summary_tests == 0
            ):
                errors.append("Unity runner executed 0 test cases")

        return errors

    def verify_and_shutdown(self, *, test_failed: bool = False) -> list[str]:
        if self._verified:
            return []
        self._verified = True

        # Shut down QEMU first so stdout and stderr files are completely flushed before scanning.
        errors: list[str] = []
        errors.extend(
            self.qemu.shutdown_and_check(
                expect_exit=self.expect_exit,
                allowed_exit_codes=self.allowed_exit_codes,
                allow_stderr=self.allow_stderr,
            )
        )
        errors.extend(self.check_guest_panics())
        errors.extend(self.check_unity_results())
        self.close()

        if errors:
            if test_failed:
                logging.error(
                    "Harness strict diagnostics after test failure:\n%s",
                    "\n".join(errors),
                )
            else:
                raise AssertionError("Harness strict check failed:\n" + "\n".join(errors))
        return errors

    def close(self) -> None:
        if self._closed:
            return
        self._closed = True
        try:
            super().close()
        finally:
            try:
                self.qemu.terminate()
            finally:
                # pexpect_proc.terminate() closes _pexpect_fr's shared fd.
                try:
                    self.pexpect_proc.terminate()
                except Exception:
                    pass
                if not self._pexpect_fr.closed:
                    try:
                        self._pexpect_fr.close()
                    except OSError:
                        pass
                if self._listener is not None and self._listener.is_alive():
                    self._listener.terminate()
                    self._listener.join(timeout=2.0)
                    if self._listener.is_alive():
                        self._listener.kill()
                        self._listener.join(timeout=2.0)


def launch_strict_qemu_dut(
    *,
    chip: ChipConfig,
    msg_queue: MessageQueue,
    meta: Meta,
    pexpect_logfile: str,
    test_case_name: str,
    qemu_bin_dir: Path | None = None,
    image_path: Path | None = None,
    efuse_path: Path | None = None,
    icount: str | None = DEFAULT_ICOUNT,
    extra_args: t.Sequence[str] = (),
    serial_mode: str = "stdio",
    app_path: str = "",
    allow_panic: bool = False,
    allow_stderr: t.Sequence[re.Pattern[str]] = (),
    allow_ignored_unity: bool = False,
    expect_exit: bool = False,
    allowed_exit_codes: t.Sequence[int] = (0,),
) -> StrictQemuDut:
    """Start StrictQemu wired into pytest-embedded's MessageQueue and PexpectProcess."""
    # StrictQemuDut runs a single DUT (dut_total=1) and stops _listener with
    # SIGTERM in close(); passing the session-scoped _stdout_lock would leave
    # the semaphore locked if SIGTERM arrives while _listener holds it.
    listener = _listener_gn(
        msg_queue=msg_queue,
        _pexpect_logfile=pexpect_logfile,
        with_timestamp=True,
        dut_index=0,
        dut_total=1,
        _stdout_lock=None,
    )
    pexpect_fr = _pexpect_fr_gn(pexpect_logfile, listener)
    pexpect_proc = pexpect_proc_fn(pexpect_fr)

    qemu_prog = resolve_qemu_binary(chip, qemu_bin_dir=qemu_bin_dir)
    app = App(app_path=app_path or meta.logdir)
    qemu = StrictQemu(
        chip=chip,
        msg_queue=msg_queue,
        meta=meta,
        qemu_prog_path=qemu_prog,
        image_path=image_path,
        efuse_path=efuse_path,
        icount=icount,
        extra_args=extra_args,
        serial_mode=serial_mode,
        app=app,
    )
    return StrictQemuDut(
        qemu=qemu,
        pexpect_proc=pexpect_proc,
        msg_queue=msg_queue,
        app=app,
        pexpect_logfile=pexpect_logfile,
        test_case_name=test_case_name,
        meta=meta,
        listener=listener,
        pexpect_fr=pexpect_fr,
        allow_panic=allow_panic,
        allow_stderr=allow_stderr,
        allow_ignored_unity=allow_ignored_unity,
        expect_exit=expect_exit,
        allowed_exit_codes=allowed_exit_codes,
    )
