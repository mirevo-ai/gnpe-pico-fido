# Changelog

## v0.1.2 - 2026-12-26

- Reproducible-build fixes, found after the local and CI hashes
  disagreed: they were different binaries (local used the upstream
  default USB ID 2E8A:10FE, CI used the pid.codes Test PID
  1209:0001) and the build date/time was embedded in the app and
  bootloader descriptors, so every build hashed differently.
- Default USB ID is now the pid.codes Test PID 1209:0001 for both
  local and CI builds (private testing only, not redistributable).
  When our own PID allocation is granted, the default will be
  changed to the allocated ID. `FIDO_USB_VID` / `FIDO_USB_PID`
  still override.
- Pin `SOURCE_DATE_EPOCH`, `ZERO_AR_DATE`, `TZ=UTC`, `LC_ALL=C`,
  `PYTHONHASHSEED=0`, and parallel level in `build.sh`; enable
  `CONFIG_APP_REPRODUCIBLE_BUILD=y` (no compile date/time in
  descriptors, paths hidden) and
  `CONFIG_APP_EXCLUDE_PROJECT_VER_VAR=y`.
- Pin managed component versions with a committed
  `dependencies.lock` (upstream manifest uses version ranges, so
  resolution could drift over time), refuse ESP-IDF versions other
  than v5.5.1, print cmake/ninja/compiler/IDF versions, and always
  build clean (stale `sdkconfig` / `build/` are removed first).
- No functional change to the firmware itself (the default USB ID
  change aside), but the binary hash changes compared with v0.1.1
  builds. Same source under the same conditions should now produce
  the same hash; local/CI agreement is to be confirmed against CI.

## v0.1.1 - 2026-12-26

- Pin the CMake generator to Ninja (`idf.py -G Ninja`) and make
  `build.sh` fail early when ninja/cmake are missing, printing
  their versions and paths.
- Document why: GitHub Actions builds use the ESP-IDF-bundled
  CMake/Ninja via `export.sh`; without ninja on PATH, idf.py silently
  falls back to Unix Makefiles, and the generator difference changes
  layout order, so the same source can produce a different hash.
  To reproduce the same hash, source `export.sh` to use the bundled
  Ninja, or build the same Ninja version yourself and put it on PATH.
- No functional change to the firmware itself, but the binary hash
  changes compared with builds made with a different generator.
