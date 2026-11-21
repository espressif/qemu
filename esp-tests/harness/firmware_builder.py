"""Build and flash-image helpers for cmakev2 multi-binary and build-file apps."""

from __future__ import annotations

import dataclasses
import json
import os
import subprocess
import sys
from pathlib import Path

from filelock import FileLock

from .chips import ChipConfig

FIRMWARE_PROJECT_DIR = Path(__file__).resolve().parent.parent / "firmware"


def _esptool_pad_flag() -> str:
    import esptool

    major = int(str(esptool.__version__).split(".", 1)[0])
    return "--pad-to-size" if major >= 5 else "--fill-flash-size"


def _idf_py_cmd(chip: ChipConfig) -> list[str]:
    idf_path = os.environ.get("IDF_PATH")
    if not idf_path:
        raise RuntimeError("IDF_PATH must be set to build ESP-IDF firmware tests")
    cmd = [sys.executable, str(Path(idf_path) / "tools" / "idf.py")]
    if chip.idf_preview:
        cmd.append("--preview")
    return cmd


@dataclasses.dataclass(frozen=True)
class FirmwareBuild:
    chip: ChipConfig
    build_dir: Path

    def app_bin(self, name: str) -> Path:
        path = self.build_dir / f"{name}.bin"
        if not path.is_file():
            raise FileNotFoundError(
                f"Firmware binary {path} not found; available bins: "
                f"{sorted(p.name for p in self.build_dir.glob('*.bin'))}"
            )
        return path

    def make_flash_image(
        self,
        app_name: str,
        out_path: Path,
        flash_size: str | None = None,
    ) -> Path:
        return merge_app_flash_image(
            chip=self.chip,
            build_dir=self.build_dir,
            app_bin=self.app_bin(app_name),
            out_path=out_path,
            flash_size=flash_size,
        )


def build_firmware_project(
    chip: ChipConfig,
    build_root: Path,
    project_dir: Path = FIRMWARE_PROJECT_DIR,
) -> FirmwareBuild:
    """Build the cmakev2 multi-binary project once per target under build_root."""
    build_dir = build_root / f"firmware-{chip.name}"
    build_dir.parent.mkdir(parents=True, exist_ok=True)
    lock = FileLock(str(build_dir.parent / f".firmware-{chip.name}.lock"))

    with lock:
        sdkconfig_path = build_dir / "sdkconfig"
        if sdkconfig_path.exists():
            sdkconfig_mtime = sdkconfig_path.stat().st_mtime
            if any(
                p.stat().st_mtime > sdkconfig_mtime
                for p in project_dir.glob("sdkconfig.defaults*")
            ):
                sdkconfig_path.unlink()

        cmd = [
            *_idf_py_cmd(chip),
            "-C",
            str(project_dir),
            "-B",
            str(build_dir),
            f"-DSDKCONFIG={sdkconfig_path}",
            f"-DIDF_TARGET={chip.name}",
            "build",
        ]
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0:
            raise RuntimeError(
                f"Firmware build failed for {chip.name} (rc={result.returncode}):\n"
                f"CMD: {' '.join(cmd)}\n"
                f"STDOUT:\n{result.stdout[-4000:]}\n"
                f"STDERR:\n{result.stderr[-4000:]}"
            )

    return FirmwareBuild(chip=chip, build_dir=build_dir)


def merge_app_flash_image(
    chip: ChipConfig,
    build_dir: Path,
    app_bin: Path,
    out_path: Path,
    flash_size: str | None = None,
) -> Path:
    """Merge bootloader, partition table, and a selected app .bin into a raw flash image."""
    flasher_args_path = build_dir / "flasher_args.json"
    with flasher_args_path.open("r", encoding="utf-8") as f:
        flasher_args = json.load(f)

    size = flash_size or flasher_args.get("flash_settings", {}).get("flash_size", "4MB")
    if size in ("keep", "detect"):
        size = "4MB"
    size = size.split("-")[0]

    flash_files: dict[str, str] = dict(flasher_args["flash_files"])
    app_offset = flasher_args["app"]["offset"]
    flash_files[app_offset] = str(app_bin)

    write_args = list(flasher_args.get("write_flash_args", ()))
    # Strip --encrypt and flash-size flags so flash_size overrides do not conflict.
    merged_args: list[str] = []
    skip_next = False
    for arg in write_args:
        if skip_next:
            skip_next = False
            continue
        if arg == "--encrypt":
            continue
        if arg in ("--flash-size", "--flash_size", "-fs"):
            skip_next = True
            continue
        if arg.startswith(("--flash-size=", "--flash_size=", "-fs=")):
            continue
        merged_args.append(arg)
    merged_args.extend(["--flash-size", size])

    for offset, rel_or_abs in sorted(flash_files.items(), key=lambda kv: int(kv[0], 0)):
        bin_path = Path(rel_or_abs)
        if not bin_path.is_absolute():
            bin_path = build_dir / bin_path
        merged_args.extend([offset, str(bin_path)])

    out_path.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        sys.executable,
        "-m",
        "esptool",
        "--chip",
        chip.name,
        "merge-bin",
        "--output",
        str(out_path),
        _esptool_pad_flag(),
        size,
        *merged_args,
    ]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(
            f"esptool merge-bin failed for {chip.name} ({app_bin.name}):\n"
            f"CMD: {' '.join(cmd)}\n"
            f"STDOUT:\n{result.stdout}\n"
            f"STDERR:\n{result.stderr}"
        )
    return out_path
