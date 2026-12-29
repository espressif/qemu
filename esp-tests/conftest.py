"""Shared pytest fixtures for esp-tests/ firmware and emulator suites."""

from __future__ import annotations

import os
import re
import typing as t
from pathlib import Path

import pytest
from pytest_embedded.utils import Meta

from harness.chips import ChipConfig, load_chips
from harness.firmware_builder import (
    CUSTOM_FIRMWARE_DIR,
    FirmwareBuild,
    build_custom_firmware,
    build_firmware_project,
)
from harness.qemu_runner import StrictQemuDut, launch_strict_qemu_dut

pytest_plugins = ["harness.plugin"]


@pytest.fixture(scope="session")
def all_chips() -> dict[str, ChipConfig]:
    return load_chips()


@pytest.fixture
def chip(chip_name: str, all_chips: dict[str, ChipConfig]) -> ChipConfig:
    return all_chips[chip_name]


@pytest.fixture(scope="session")
def _firmware_build_cache(request: pytest.FixtureRequest) -> dict[str, FirmwareBuild]:
    return {}


@pytest.fixture
def firmware_build(
    chip: ChipConfig,
    request: pytest.FixtureRequest,
    _firmware_build_cache: dict[str, FirmwareBuild],
) -> FirmwareBuild:
    from harness.plugin import resolve_build_root

    if chip.name not in _firmware_build_cache:
        build_root = resolve_build_root(request.config)
        _firmware_build_cache[chip.name] = build_firmware_project(chip, build_root)
    return _firmware_build_cache[chip.name]


@pytest.fixture
def qemu_launcher(
    request: pytest.FixtureRequest,
    _mp_manager,
    _stdout_lock,
    session_tempdir: str,
    port_target_cache: dict[str, str],
    port_app_cache: dict[str, str],
) -> t.Iterator[t.Callable[..., StrictQemuDut]]:
    """Launch a StrictQemuDut registered for automatic strict verification and QMP shutdown."""
    from harness.plugin import marker_dut_options, register_item_dut, resolve_qemu_bin_dir

    launched: list[StrictQemuDut] = []
    defaults = marker_dut_options(request.node, request.config)
    qemu_bin_dir = resolve_qemu_bin_dir(request.config)

    def _launch(
        chip: ChipConfig,
        *,
        image_path: Path | None = None,
        efuse_path: Path | None = None,
        use_default_efuse: bool = False,
        icount: str | None = ...,  # type: ignore[assignment]
        extra_args: t.Sequence[str] = (),
        serial_mode: str = "stdio",
        allow_panic: bool | None = None,
        allow_stderr: t.Sequence[str | re.Pattern[str]] = (),
        allow_ignored_unity: bool | None = None,
        expect_exit: bool | None = None,
        allowed_exit_codes: t.Sequence[int] | None = None,
    ) -> StrictQemuDut:
        idx = len(launched)
        # Match pytest-embedded's <session_tempdir>/<test_case_name>/dut*.log layout
        # so JunitMerger locates and merges Unity sub-reports automatically.
        logdir = os.path.join(session_tempdir, request.node.name)
        os.makedirs(logdir, exist_ok=True)
        meta = Meta(logdir, port_target_cache, port_app_cache, ".log")
        dut_stem = "dut" if idx == 0 else f"dut-{idx}"
        pexpect_logfile = os.path.join(logdir, f"{dut_stem}.log")

        if use_default_efuse and efuse_path is None:
            efuse_path = Path(logdir) / f"{chip.name}_efuse.bin"
            efuse_path.write_bytes(chip.efuse_bytes())

        merged_stderr = list(defaults["allow_stderr"])
        for pat in allow_stderr:
            merged_stderr.append(re.compile(pat) if isinstance(pat, str) else pat)

        dut = launch_strict_qemu_dut(
            chip=chip,
            msg_queue=_mp_manager.MessageQueue(),
            meta=meta,
            pexpect_logfile=pexpect_logfile,
            test_case_name=request.node.name,
            qemu_bin_dir=qemu_bin_dir,
            image_path=image_path,
            efuse_path=efuse_path,
            icount=defaults["icount"] if icount is ... else icount,
            extra_args=extra_args,
            serial_mode=serial_mode,
            allow_panic=defaults["allow_panic"] if allow_panic is None else allow_panic,
            allow_stderr=tuple(merged_stderr),
            allow_ignored_unity=(
                defaults["allow_ignored_unity"]
                if allow_ignored_unity is None
                else allow_ignored_unity
            ),
            expect_exit=defaults["expect_exit"] if expect_exit is None else expect_exit,
            allowed_exit_codes=(
                defaults["allowed_exit_codes"]
                if allowed_exit_codes is None
                else tuple(allowed_exit_codes)
            ),
            stdout_lock=_stdout_lock,
        )
        launched.append(dut)
        register_item_dut(request.node, dut)
        return dut

    yield _launch

    for dut in launched:
        dut.close()


@pytest.fixture(scope="session")
def _custom_firmware_build_cache(request: pytest.FixtureRequest) -> dict[tuple[str, str, str], FirmwareBuild]:
    return {}


@pytest.fixture
def build_custom_firmware_app(
    chip: ChipConfig,
    request: pytest.FixtureRequest,
    _custom_firmware_build_cache: dict[tuple[str, str, str], FirmwareBuild],
) -> t.Callable[..., FirmwareBuild]:
    """Build and cache a standalone custom-config firmware app for the current chip."""
    from harness.plugin import resolve_build_root

    def _build(
        source_name: str | Path,
        *,
        extra_config: t.Sequence[str] = (),
        variant: str = "",
    ) -> FirmwareBuild:
        src = Path(source_name)
        if not src.is_absolute():
            src = CUSTOM_FIRMWARE_DIR / src
        key = (chip.name, str(src.resolve()), variant or ",".join(extra_config))
        if key not in _custom_firmware_build_cache:
            build_root = resolve_build_root(request.config)
            _custom_firmware_build_cache[key] = build_custom_firmware(
                chip,
                src,
                build_root,
                extra_config=extra_config,
                variant=variant,
            )
        return _custom_firmware_build_cache[key]

    return _build


@pytest.fixture
def run_custom_firmware(
    chip: ChipConfig,
    build_custom_firmware_app: t.Callable[..., FirmwareBuild],
    qemu_launcher: t.Callable[..., StrictQemuDut],
    tmp_path: Path,
) -> t.Callable[..., StrictQemuDut]:
    """Build a standalone custom-config app, merge its flash image, and boot StrictQemu."""

    def _run(
        source_name: str | Path,
        *,
        extra_config: t.Sequence[str] = (),
        variant: str = "",
        flash_size: str | None = None,
        use_default_efuse: bool = True,
        extra_args: t.Sequence[str] = (),
        **kwargs: t.Any,
    ) -> StrictQemuDut:
        fw = build_custom_firmware_app(source_name, extra_config=extra_config, variant=variant)
        stem = Path(source_name).stem
        flash_img = tmp_path / f"{chip.name}_{stem}_flash.bin"
        fw.make_flash_image(stem, flash_img, flash_size=flash_size)
        return qemu_launcher(
            chip,
            image_path=flash_img,
            use_default_efuse=use_default_efuse,
            extra_args=extra_args,
            **kwargs,
        )

    return _run


@pytest.fixture
def run_firmware(
    chip: ChipConfig,
    firmware_build: FirmwareBuild,
    qemu_launcher: t.Callable[..., StrictQemuDut],
    tmp_path: Path,
) -> t.Callable[..., StrictQemuDut]:
    """Merge a firmware app from the cmakev2 multi-binary build and boot it in StrictQemu."""

    def _run(
        app_name: str,
        *,
        flash_size: str | None = None,
        use_default_efuse: bool = True,
        extra_args: t.Sequence[str] = (),
        **kwargs: t.Any,
    ) -> StrictQemuDut:
        flash_img = tmp_path / f"{chip.name}_{app_name}_flash.bin"
        firmware_build.make_flash_image(app_name, flash_img, flash_size=flash_size)
        return qemu_launcher(
            chip,
            image_path=flash_img,
            use_default_efuse=use_default_efuse,
            extra_args=extra_args,
            **kwargs,
        )

    return _run
