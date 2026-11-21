"""Target capability filtering over IDF SOC_* headers and QEMU_* flags."""

from __future__ import annotations

import os
from typing import Any, Mapping, Sequence

from .chips import ChipConfig, load_chips

_REGISTERED_ATTRS: set[str] = set()
_ACTIVE_CHIPS: Mapping[str, ChipConfig] | None = None


def _ensure_soc_header_loaded(target: str, *, require_idf: bool) -> None:
    from esp_bool_parser import constants as ebp_constants
    from esp_bool_parser import soc_header as ebp_soc

    idf_path = os.getenv("IDF_PATH")
    if idf_path and os.path.abspath(idf_path) != ebp_constants.IDF_PATH:
        ebp_constants.IDF_PATH = os.path.abspath(idf_path)
        ebp_soc.IDF_PATH = ebp_constants.IDF_PATH
        ebp_soc.SOC_HEADERS.clear()

    if target not in ebp_soc.SOC_HEADERS:
        if not idf_path:
            if require_idf:
                raise RuntimeError(
                    f"Cannot evaluate SOC_* capabilities for {target!r}: IDF_PATH is not set"
                )
            ebp_soc.SOC_HEADERS[target] = {}  # type: ignore[assignment]
            return
        ebp_soc.SOC_HEADERS[target] = ebp_soc.SocHeader(target)


def register_qemu_capabilities(chips: Mapping[str, ChipConfig] | None = None) -> None:
    """Register every QEMU_* key from chip.toml into esp_bool_parser."""
    global _ACTIVE_CHIPS
    from esp_bool_parser import register_addition_attribute
    from esp_bool_parser.bool_parser import ChipAttr

    chip_map = chips if chips is not None else load_chips()
    if chip_map is not _ACTIVE_CHIPS:
        _ACTIVE_CHIPS = chip_map
        ChipAttr.get_value.cache_clear()

    all_keys: set[str] = set()
    for cfg in chip_map.values():
        all_keys.update(cfg.capabilities.keys())

    for key in sorted(all_keys):
        if key in _REGISTERED_ATTRS:
            continue

        def _getter(attr_name: str = key, *, target: str = "", config_name: str = "") -> Any:  # noqa: ARG001
            current_chips = _ACTIVE_CHIPS if _ACTIVE_CHIPS is not None else load_chips()
            cfg = current_chips.get(target)
            if cfg is None:
                return 0
            return cfg.capabilities.get(attr_name, 0)

        register_addition_attribute(key, _getter)
        _REGISTERED_ATTRS.add(key)


def eval_requires(
    expr: str,
    target: str,
    chips: Mapping[str, ChipConfig] | None = None,
) -> bool:
    """Evaluate an esp_bool_parser requires expression for a single chip."""
    from esp_bool_parser import parse_bool_expr

    register_qemu_capabilities(chips)
    _ensure_soc_header_loaded(target, require_idf=("SOC_" in expr or "ESP_ROM_" in expr))

    stmt = parse_bool_expr(expr)
    return bool(stmt.get_value(target, ""))


def filter_targets(
    targets: Sequence[str],
    requires_exprs: Sequence[str],
    chips: Mapping[str, ChipConfig] | None = None,
) -> list[str]:
    """Return targets satisfying every requires expression."""
    matched: list[str] = []
    for target in targets:
        if all(eval_requires(expr, target, chips=chips) for expr in requires_exprs):
            matched.append(target)
    return matched
