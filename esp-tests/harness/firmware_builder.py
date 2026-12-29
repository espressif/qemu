"""Build and flash-image helpers for cmakev2 multi-binary and build-file apps."""

from __future__ import annotations

import dataclasses
import json
import os
import re
import subprocess
import sys
import typing as t
from pathlib import Path

import yaml
from filelock import FileLock

from .chips import ChipConfig

FIRMWARE_PROJECT_DIR = Path(__file__).resolve().parent.parent / "firmware"
CUSTOM_FIRMWARE_DIR = FIRMWARE_PROJECT_DIR / "custom"

_FRONTMATTER_MARKER = "idf-build-file:"
_BLOCK_COMMENT_RE = re.compile(r"/\*(.+?)\*/", re.DOTALL)


def _is_bool_or_number(value: str) -> bool:
    if value in ("y", "n", ""):
        return True
    try:
        int(value, 0)
        return True
    except ValueError:
        return False


def _cmake_quote(value: str) -> str:
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def _write_if_changed(path: Path, content: str) -> bool:
    if path.exists() and path.read_text(encoding="utf-8") == content:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8")
    return True


def parse_build_file_frontmatter(source_file: Path) -> dict[str, t.Any]:
    """Parse idf-build-file YAML frontmatter from a standalone C/C++ source file."""
    content = source_file.read_text(encoding="utf-8")
    for match in _BLOCK_COMMENT_RE.finditer(content):
        body = match.group(1)
        if _FRONTMATTER_MARKER not in body:
            continue
        yaml_lines: list[str] = []
        found = False
        for line in body.splitlines():
            if not found:
                if line.strip().startswith(_FRONTMATTER_MARKER):
                    yaml_lines.append(line)
                    found = True
            else:
                yaml_lines.append(line)
        if not yaml_lines:
            continue
        parsed = yaml.safe_load("\n".join(yaml_lines))
        if isinstance(parsed, dict) and "idf-build-file" in parsed:
            return parsed["idf-build-file"] or {}
    return {}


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

    def flasher_args(self) -> dict[str, t.Any]:
        with (self.build_dir / "flasher_args.json").open("r", encoding="utf-8") as f:
            return json.load(f)

    def flash_files(self, app_name: str | None = None) -> dict[int, Path]:
        """Return {flash_offset: absolute_bin_path}, optionally substituting app_name."""
        args = self.flasher_args()
        files: dict[int, Path] = {}
        for offset_str, rel_or_abs in args["flash_files"].items():
            p = Path(rel_or_abs)
            if not p.is_absolute():
                p = self.build_dir / p
            files[int(offset_str, 0)] = p
        if app_name is not None:
            app_offset = int(args["app"]["offset"], 0)
            files[app_offset] = self.app_bin(app_name)
        return dict(sorted(files.items()))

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


def build_custom_firmware(
    chip: ChipConfig,
    source_file: Path,
    build_root: Path,
    *,
    extra_config: t.Sequence[str] = (),
    variant: str = "",
) -> FirmwareBuild:
    """Build a standalone idf-build-file C source with custom sdkconfig under build_root."""
    source_file = source_file.resolve()
    frontmatter = parse_build_file_frontmatter(source_file)
    stem = source_file.stem
    suffix = f"-{variant}" if variant else ""
    container_dir = build_root / f"custom-{stem}{suffix}-{chip.name}"
    build_dir = container_dir / "build"
    main_dir = container_dir / "main"
    container_dir.parent.mkdir(parents=True, exist_ok=True)
    lock = FileLock(str(container_dir.parent / f".custom-{stem}{suffix}-{chip.name}.lock"))

    with lock:
        top_cmake = (
            "cmake_minimum_required(VERSION 3.22)\n\n"
            "include($ENV{IDF_PATH}/tools/cmakev2/idf.cmake)\n"
            f"project({stem} C CXX ASM)\n"
            "idf_project_default()\n"
        )
        _write_if_changed(container_dir / "CMakeLists.txt", top_cmake)
        _write_if_changed(main_dir / source_file.name, source_file.read_text(encoding="utf-8"))

        deps = [d for d in frontmatter.get("dependencies", ()) if isinstance(d, str) and "/" not in d]
        requires_clause = f"\n                    PRIV_REQUIRES {' '.join(deps)}" if deps else ""
        main_cmake = (
            f'idf_component_register(SRCS "{source_file.name}"\n'
            f'                    INCLUDE_DIRS "."{requires_clause})\n'
        )
        compile_options = frontmatter.get("compile_options", ())
        if compile_options:
            quoted = " ".join(_cmake_quote(str(opt)) for opt in compile_options)
            main_cmake += f"target_compile_options(${{COMPONENT_LIB}} PRIVATE {quoted})\n"
        _write_if_changed(main_dir / "CMakeLists.txt", main_cmake)

        raw_cfg = list(frontmatter.get("config", ())) + list(extra_config)
        processed_cfg: list[str] = []
        for item in raw_cfg:
            line = str(item)
            if "=" in line:
                key, value = line.split("=", 1)
                if not (value.startswith('"') and value.endswith('"')) and not _is_bool_or_number(value):
                    line = f'{key}="{value}"'
            processed_cfg.append(line)
        sdkconfig_defaults = "\n".join(processed_cfg) + ("\n" if processed_cfg else "")
        sdkconfig_path = build_dir / "sdkconfig"
        if _write_if_changed(container_dir / "sdkconfig.defaults", sdkconfig_defaults):
            if sdkconfig_path.exists():
                sdkconfig_path.unlink()

        cmd = [
            *_idf_py_cmd(chip),
            "-C",
            str(container_dir),
            "-B",
            str(build_dir),
            f"-DSDKCONFIG={sdkconfig_path}",
            f"-DIDF_TARGET={chip.name}",
            "build",
        ]
        result = subprocess.run(cmd, capture_output=True, text=True)
        if result.returncode != 0:
            raise RuntimeError(
                f"Custom firmware build failed for {chip.name} ({source_file.name}, rc={result.returncode}):\n"
                f"CMD: {' '.join(cmd)}\n"
                f"STDOUT:\n{result.stdout[-4000:]}\n"
                f"STDERR:\n{result.stderr[-4000:]}"
            )

    return FirmwareBuild(chip=chip, build_dir=build_dir)


def merge_raw_binaries(
    out_path: Path,
    size_bytes: int,
    segments: t.Sequence[tuple[int, Path]],
) -> Path:
    """Create a 0xFF-filled raw flash image and place binary segments at given offsets."""
    out_path.parent.mkdir(parents=True, exist_ok=True)
    with out_path.open("wb") as out_f:
        out_f.write(b"\xff" * size_bytes)
        for offset, seg_path in segments:
            data = seg_path.read_bytes()
            if offset + len(data) > size_bytes:
                raise ValueError(
                    f"Segment {seg_path} at 0x{offset:x} ({len(data)} bytes) exceeds image size {size_bytes}"
                )
            out_f.seek(offset, os.SEEK_SET)
            out_f.write(data)
    return out_path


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
