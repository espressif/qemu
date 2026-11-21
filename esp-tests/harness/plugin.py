"""Pytest plugin for chip discovery, capability filtering, gap xfails, and strict QEMU checks."""

from __future__ import annotations

import os
import re
from pathlib import Path
from typing import Any, Mapping

import pytest

from .capabilities import eval_requires, register_qemu_capabilities
from .chips import ChipConfig, load_chips
from .qemu_runner import DEFAULT_ICOUNT, StrictQemuDut

_DUTS_KEY = pytest.StashKey[list[StrictQemuDut]]()


def pytest_addoption(parser: pytest.Parser) -> None:
    group = parser.getgroup("esp-qemu")
    group.addoption(
        "--esp-targets",
        action="store",
        default="all",
        help="Comma-separated list of ESP targets to run, or 'all' (default: all).",
    )
    group.addoption(
        "--esp-arch",
        action="store",
        default=None,
        help="Filter ESP targets by architecture ('xtensa' or 'riscv32').",
    )
    group.addoption(
        "--esp-shard",
        action="store",
        default=None,
        help="Shard selected targets deterministically as K/N (1-based, e.g. '1/2').",
    )
    group.addoption(
        "--qemu-bin-dir",
        action="store",
        default=None,
        help="Directory containing qemu-system-xtensa and qemu-system-riscv32.",
    )
    group.addoption(
        "--esp-build-dir",
        action="store",
        default=None,
        help="Directory for cached ESP-IDF firmware test builds.",
    )
    group.addoption(
        "--esp-icount",
        action="store",
        default=DEFAULT_ICOUNT,
        help=f"Default -icount option for firmware tests (default: {DEFAULT_ICOUNT!r}; 'none' disables).",
    )


def pytest_configure(config: pytest.Config) -> None:
    config.addinivalue_line(
        "markers",
        "requires(expr): run only on chips satisfying an esp_bool_parser expression over SOC_* and QEMU_*",
    )
    config.addinivalue_line(
        "markers",
        "no_icount: opt out of QEMU -icount virtual time for real-time host interactions",
    )
    config.addinivalue_line(
        "markers",
        "allow_panic: allow guest panic/reset patterns in UART output",
    )
    config.addinivalue_line(
        "markers",
        "allow_stderr(*patterns): allow matching regex patterns in QEMU stderr",
    )
    config.addinivalue_line(
        "markers",
        "allow_ignored_unity: allow Unity IGNORE test cases without failing",
    )
    config.addinivalue_line(
        "markers",
        "expect_qemu_exit(*codes): allow QEMU to exit before QMP quit with listed return codes",
    )


def select_targets(
    chips: Mapping[str, ChipConfig],
    *,
    raw_targets: str = "all",
    arch: str | None = None,
    shard: str | None = None,
) -> list[str]:
    """Resolve --esp-targets, --esp-arch, and --esp-shard against loaded chips."""
    if raw_targets == "all":
        selected = sorted(chips.keys())
    else:
        requested = [t.strip() for t in raw_targets.split(",") if t.strip()]
        unknown = [t for t in requested if t not in chips]
        if unknown:
            raise pytest.UsageError(
                f"Unknown --esp-targets: {', '.join(unknown)}. Valid chips: {', '.join(sorted(chips.keys()))}"
            )
        selected = requested

    if arch:
        valid_arches = sorted({cfg.arch for cfg in chips.values()})
        if arch not in valid_arches:
            raise pytest.UsageError(
                f"Unknown --esp-arch {arch!r}. Valid architectures: {', '.join(valid_arches)}"
            )
        selected = [name for name in selected if chips[name].arch == arch]

    if shard:
        m = re.fullmatch(r"(\d+)/(\d+)", shard.strip())
        if not m:
            raise pytest.UsageError(f"Invalid --esp-shard {shard!r}; expected K/N (e.g. 1/2)")
        index, total = int(m.group(1)), int(m.group(2))
        if total < 1 or not (1 <= index <= total):
            raise pytest.UsageError(
                f"Invalid --esp-shard {shard!r}; require 1 <= K <= N and N >= 1"
            )
        base, rem = divmod(len(selected), total)
        start = (index - 1) * base + min(index - 1, rem)
        end = start + base + (1 if index - 1 < rem else 0)
        selected = selected[start:end]

    return selected


def _selected_targets(config: pytest.Config) -> list[str]:
    return select_targets(
        load_chips(),
        raw_targets=config.getoption("esp_targets") or "all",
        arch=config.getoption("esp_arch"),
        shard=config.getoption("esp_shard"),
    )


def pytest_generate_tests(metafunc: pytest.Metafunc) -> None:
    if "chip_name" in metafunc.fixturenames:
        targets = _selected_targets(metafunc.config)
        metafunc.parametrize("chip_name", targets, ids=targets)


def _item_target(item: pytest.Item) -> str | None:
    callspec = getattr(item, "callspec", None)
    if callspec is None:
        return None
    for key in ("chip_name", "target"):
        val = callspec.params.get(key)
        if isinstance(val, str):
            return val
    return None


def _gap_candidates(item: pytest.Item) -> list[str]:
    candidates = [item.name]
    orig = getattr(item, "originalname", None)
    if orig:
        candidates.append(orig)
    callspec = getattr(item, "callspec", None)
    if callspec is not None:
        fw_app = callspec.params.get("firmware_app")
        if isinstance(fw_app, str):
            candidates.append(fw_app)
            if orig:
                candidates.append(f"{orig}[{fw_app}]")
    return candidates


def validate_requires_expression(
    expr: str,
    chips: Mapping[str, ChipConfig],
    *,
    owner: str = "",
) -> None:
    """Reject requires expressions that match zero chips across all supported targets."""
    if not any(eval_requires(expr, name, chips=chips) for name in chips):
        where = f" on {owner}" if owner else ""
        raise pytest.UsageError(
            f"requires({expr!r}){where} matched 0 chips; "
            "check for typos in SOC_* or QEMU_* capability names"
        )


def pytest_collection_modifyitems(config: pytest.Config, items: list[pytest.Item]) -> None:
    chips = load_chips()
    register_qemu_capabilities(chips)

    validated_exprs: set[str] = set()
    kept: list[pytest.Item] = []
    deselected: list[pytest.Item] = []

    for item in items:
        target = _item_target(item)
        requires_markers = list(item.iter_markers("requires"))

        if requires_markers:
            exprs = [str(m.args[0]) for m in requires_markers]
            for expr in exprs:
                if expr not in validated_exprs:
                    validate_requires_expression(
                        expr, chips, owner=getattr(item, "originalname", item.name)
                    )
                    validated_exprs.add(expr)
            if target is not None and not all(
                eval_requires(expr, target, chips=chips) for expr in exprs
            ):
                deselected.append(item)
                continue

        if target is not None and target in chips:
            gap = chips[target].find_gap(_gap_candidates(item))
            if gap is not None:
                item.add_marker(
                    pytest.mark.xfail(
                        reason=f"gap/{gap.area}: {gap.reason}",
                        strict=True,
                    )
                )

        kept.append(item)

    if deselected:
        config.hook.pytest_deselected(items=deselected)
        items[:] = kept


def register_item_dut(item: pytest.Item, dut: StrictQemuDut) -> None:
    """Attach a StrictQemuDut to the current test item for call-phase verification."""
    duts = item.stash.get(_DUTS_KEY, None)
    if duts is None:
        duts = []
        item.stash[_DUTS_KEY] = duts
    duts.append(dut)


def marker_dut_options(item: pytest.Item, config: pytest.Config) -> dict[str, Any]:
    """Extract strict harness options from markers on the current test item."""
    allow_panic = item.get_closest_marker("allow_panic") is not None
    allow_ignored = item.get_closest_marker("allow_ignored_unity") is not None
    no_icount = item.get_closest_marker("no_icount") is not None

    stderr_patterns: list[re.Pattern[str]] = []
    for m in item.iter_markers("allow_stderr"):
        for pat in m.args:
            stderr_patterns.append(re.compile(pat) if isinstance(pat, str) else pat)

    exit_marker = item.get_closest_marker("expect_qemu_exit")
    expect_exit = exit_marker is not None
    allowed_codes = tuple(int(c) for c in exit_marker.args) if (exit_marker and exit_marker.args) else (0,)

    icount_opt = config.getoption("esp_icount")
    icount = None if (no_icount or not icount_opt or icount_opt.lower() == "none") else str(icount_opt)

    return {
        "icount": icount,
        "allow_panic": allow_panic,
        "allow_stderr": tuple(stderr_patterns),
        "allow_ignored_unity": allow_ignored,
        "expect_exit": expect_exit,
        "allowed_exit_codes": allowed_codes,
    }


@pytest.hookimpl(wrapper=True)
def pytest_runtest_call(item: pytest.Item):
    test_failed = False
    try:
        return (yield)
    except BaseException:
        test_failed = True
        raise
    finally:
        duts = item.stash.get(_DUTS_KEY, ())
        errors: list[str] = []
        for dut in duts:
            try:
                diag = dut.verify_and_shutdown(test_failed=test_failed)
                if diag:
                    errors.extend(diag)
            except AssertionError as exc:
                errors.append(str(exc))

        if errors:
            if test_failed:
                item.add_report_section("call", "harness-diagnostics", "\n".join(errors))
            else:
                raise AssertionError("\n\n".join(errors))


def resolve_build_root(config: pytest.Config) -> Path:
    opt = config.getoption("esp_build_dir") or os.environ.get("ESP_TESTS_BUILD_DIR")
    if opt:
        return Path(opt).resolve()
    return (Path(__file__).resolve().parent.parent / ".build").resolve()


def resolve_qemu_bin_dir(config: pytest.Config) -> Path | None:
    opt = config.getoption("qemu_bin_dir") or os.environ.get("QEMU_BIN_DIR")
    if opt:
        return Path(opt).resolve()
    repo_build = Path(__file__).resolve().parent.parent.parent / "build"
    if repo_build.is_dir():
        return repo_build
    return None
