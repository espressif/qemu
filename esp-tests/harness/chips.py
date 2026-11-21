"""Per-chip metadata and gap (strict xfail) loader for esp-tests/chips/<chip>/."""

from __future__ import annotations

import binascii
import dataclasses
import fnmatch
import tomllib
from functools import lru_cache
from pathlib import Path
from typing import Any, Iterable

CHIPS_DIR = Path(__file__).resolve().parent.parent / "chips"


@dataclasses.dataclass(frozen=True)
class GapEntry:
    area: str
    test: str
    reason: str

    def matches(self, candidates: Iterable[str]) -> bool:
        has_glob = any(ch in self.test for ch in "*?[")
        for name in candidates:
            if has_glob:
                if fnmatch.fnmatchcase(name, self.test):
                    return True
            elif name == self.test:
                return True
        return False


@dataclasses.dataclass(frozen=True)
class FlashEncryptionConfig:
    scheme: str = "--aes-xts"
    key_type: str = "XTS_AES_128_KEY"
    key_block: str = "BLOCK_KEY0"
    efuses: tuple[str, ...] = ("SPI_BOOT_CRYPT_CNT=0x1",)


@dataclasses.dataclass(frozen=True)
class ChipConfig:
    name: str
    arch: str
    qemu_binary: str
    cores: int
    bootloader_addr: int
    strap_mode: int
    rev: str
    rom_greeting: str
    rom_rstboot: str
    esptool_chip_info: str
    idf_preview: bool
    psram_qemu_args: tuple[str, ...]
    psram_sdkconfig: tuple[str, ...]
    efuse_hex: str | None
    efuse_base_reg: int
    efuse_size: int
    efuse_regs: tuple[tuple[int, int], ...]
    flash_encryption: FlashEncryptionConfig
    capabilities: dict[str, Any]
    gaps: tuple[GapEntry, ...]

    def efuse_bytes(self) -> bytes:
        """Build the default eFuse binary image for this chip."""
        if self.efuse_hex is not None:
            return binascii.unhexlify(self.efuse_hex)
        image = bytearray(self.efuse_size)
        for reg, value in self.efuse_regs:
            offset = reg - self.efuse_base_reg
            image[offset : offset + 4] = value.to_bytes(4, "little")
        return bytes(image)

    def find_gap(self, candidates: Iterable[str]) -> GapEntry | None:
        candidate_list = list(candidates)
        for gap in self.gaps:
            if gap.matches(candidate_list):
                return gap
        return None


def _load_gaps(chip_dir: Path) -> tuple[GapEntry, ...]:
    gaps_dir = chip_dir / "gaps"
    if not gaps_dir.is_dir():
        return ()

    entries: list[GapEntry] = []
    for path in sorted(gaps_dir.glob("*.toml")):
        area = path.stem
        with path.open("rb") as f:
            data = tomllib.load(f)
        for item in data.get("xfail", ()):
            entries.append(
                GapEntry(
                    area=area,
                    test=str(item["test"]),
                    reason=str(item["reason"]),
                )
            )
    return tuple(entries)


def _load_chip(chip_dir: Path) -> ChipConfig:
    with (chip_dir / "chip.toml").open("rb") as f:
        data = tomllib.load(f)

    chip = data["chip"]
    efuse = data.get("efuse", {})
    fe = data.get("flash_encryption", {})
    arch = str(chip["arch"])
    qemu_binary = str(chip.get("qemu_binary") or f"qemu-system-{arch}")
    caps = dict(data.get("capabilities", {}))
    caps.setdefault("QEMU_ARCH", arch)

    regs_raw = efuse.get("regs", {})
    regs = tuple(sorted((int(k, 0), int(v)) for k, v in regs_raw.items()))

    return ChipConfig(
        name=str(chip["name"]),
        arch=arch,
        qemu_binary=qemu_binary,
        cores=int(chip["cores"]),
        bootloader_addr=int(chip["bootloader_addr"]),
        strap_mode=int(chip["strap_mode"]),
        rev=str(chip["rev"]),
        rom_greeting=str(chip["rom_greeting"]),
        rom_rstboot=str(chip["rom_rstboot"]),
        esptool_chip_info=str(chip["esptool_chip_info"]),
        idf_preview=bool(chip.get("idf_preview", False)),
        psram_qemu_args=tuple(chip.get("psram_qemu_args", ())),
        psram_sdkconfig=tuple(chip.get("psram_sdkconfig", ())),
        efuse_hex=efuse.get("hex"),
        efuse_base_reg=int(efuse.get("base_reg", 0x2C)),
        efuse_size=int(efuse.get("size", 1024)),
        efuse_regs=regs,
        flash_encryption=FlashEncryptionConfig(
            scheme=str(fe.get("scheme", "--aes-xts")),
            key_type=str(fe.get("key_type", "XTS_AES_128_KEY")),
            key_block=str(fe.get("key_block", "BLOCK_KEY0")),
            efuses=tuple(fe.get("efuses", ("SPI_BOOT_CRYPT_CNT=0x1",))),
        ),
        capabilities=caps,
        gaps=_load_gaps(chip_dir),
    )


@lru_cache(maxsize=4)
def load_chips(chips_dir: Path = CHIPS_DIR) -> dict[str, ChipConfig]:
    """Load every esp-tests/chips/<chip>/chip.toml and its gaps/*.toml."""
    chips: dict[str, ChipConfig] = {}
    for toml_path in sorted(chips_dir.glob("*/chip.toml")):
        cfg = _load_chip(toml_path.parent)
        if cfg.name != toml_path.parent.name:
            raise ValueError(
                f"chip.toml name {cfg.name!r} does not match directory {toml_path.parent.name!r}"
            )
        chips[cfg.name] = cfg
    if not chips:
        raise RuntimeError(f"No chip.toml files found under {chips_dir}")
    return chips
