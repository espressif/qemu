# esp-tests

Pytest harness, per-chip metadata, and firmware/emulator test suites for the ESP QEMU fork.

## Layout

- `harness/`: local `pytest-embedded` extension providing strict failure checks, capability filtering, gap xfails, and `cmakev2` build helpers.
- `chips/<chip>/chip.toml`: static metadata, default eFuse values, and `QEMU_*` structural capability flags for each supported chip (`qemu_binary` and `QEMU_ARCH` are derived from `arch`).
- `chips/<chip>/gaps/<area>.toml`: unimplemented-feature entries applied as strict `pytest.mark.xfail`. Remove or trim entries when implementing a feature.
- `firmware/`: `cmakev2` multi-binary project auto-discovering `tests/*.c` (parsing built-in `dependencies` and `compile_options` from `idf-build-file:` frontmatter) plus optional `tests/<test>.cmake` files for extra sources or target-specific rules. Standalone custom-config tests (QIO flash, PSRAM, flash encryption) are in `firmware/custom/` and use `idf-build-file:` frontmatter. Every `.c` test file also builds standalone via `idf.py build-file`.
- `emulator/`: QEMU-only tests (ROM boot, QMP, `esptool` download-mode flashing, GDB, replay).
- `tests/`: unit tests for the harness itself.

## Running tests

Activate ESP-IDF with the `ci` Python feature installed and run `pytest` with QEMU binaries in `PATH` or passed via `--qemu-bin-dir`:

```sh
pytest esp-tests --qemu-bin-dir ./build --esp-targets esp32c3 --junitxml=junit.xml
pytest esp-tests --qemu-bin-dir ./build --esp-arch riscv32 --esp-shard 1/2
```

Run only harness unit tests (no QEMU or IDF build required):

```sh
pytest esp-tests/tests
```

Run a standalone firmware test file directly with `idf.py build-file`:

```sh
# QEMU
PATH=$PWD/build:$PATH IDF_TARGET=esp32c3 idf.py build-file esp-tests/firmware/tests/boot_smoke.c qemu

# Real hardware via donut
donut run --tags esp32c3 -- eim run "IDF_TARGET=esp32c3 idf.py build-file esp-tests/firmware/tests/boot_smoke.c flash monitor"
```

## Target selection and markers

- `@pytest.mark.requires("SOC_SPIRAM_SUPPORTED == 1 and QEMU_OPENETH == 1")`: evaluate an `esp_bool_parser` expression over IDF `SOC_*` headers and `QEMU_*` flags from `chip.toml`. Expressions matching zero supported chips fail collection as a usage error.
- `@pytest.mark.no_icount`: disable the default `-icount shift=3` virtual-time flag for real-time host interactions.
- `@pytest.mark.allow_panic`, `@pytest.mark.allow_stderr(...)`, `@pytest.mark.allow_ignored_unity`, `@pytest.mark.expect_qemu_exit(...)`: opt out of specific strict harness checks when a test intentionally triggers them.
