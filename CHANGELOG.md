# Changelog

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
