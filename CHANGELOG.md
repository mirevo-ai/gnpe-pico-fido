# Changelog

## v0.1.5 - 2026-12-29

- build.sh: `FORCE_BUTTON_WAIT=1 ./build.sh` builds a personal variant
  with the upstream `FORCE_BUTTON_WAIT` option on (button press always
  required, 30 s timeout, no phy `up_btn` configuration needed). The
  artifact is named `pico_fido_esp32-s3_gnpe_forcebtn.bin` to keep it
  apart from the default build. The default build (distribution / CI)
  is unchanged and its binary hash does not change.
  - Rationale: button wait is opt-in upstream and the phy `up_btn`
    setting normally requires the paid PicoKey App. Writing phy over
    CCID is possible but risks wiping the whole phy record if done
    without read-modify-write, and the Windows CCID driver binding for
    the Test PID is unverified. The compile-time option touches no
    device-side settings and survives erase-flash.
  - No conflict with the LCD wake-up use of the BOOT button (GPIO0):
    both the LCD task and the SDK button task only poll-read the pin,
    and while a button wait is active the LCD shows the full-screen
    prompt and freezes the fade-in logic.
- README: correct the button-wait description (per-credential button
  requirement alone does not start a wait; phy `up_btn` or a
  `FORCE_BUTTON_WAIT` build does) and document the forcebtn build.
- Real-device button-prompt confirmation pending for the forcebtn
  build.

## v0.1.4 - 2026-12-29

- Move the ESP-IDF pin from v5.5.1 to v6.1.1. The binary hash changes.
  CI workflow container must be changed to espressif/idf:v6.1.1 by hand
  (workflow files cannot be edited through the GitHub connector), so
  CI will fail until that is done; do not push before updating it.
- New `patches/pico-keys-sdk-idf6.patch` (ESP32 side only; RP2040,
  RP2350 and emulation builds are unaffected):
  - On IDF >= 6, drop the hardware crypto alt implementations
    (AES/GCM/SHA1/SHA256/SHA512/MPI) borrowed from the IDF 5.x mbedtls
    port layout, which IDF 6.x moved/removed (PSA-driver layout), and
    use the plain mbedtls 3.6.8 software implementations, the same
    configuration as the RP2040 build. A security key signs once per
    authentication, so hardware acceleration is not needed for usable
    performance. IDF 5.x keeps the hardware alt path (version
    conditional), so the patch is upstream-PR shaped.
  - Add a minimal `psa_hash_*` shim: IDF 6.x bootloader_support calls
    the PSA hash API expecting the IDF mbedtls component to provide
    it; this SDK replaces that component with mbedtls 3.6.8, which has
    no PSA layer. SHA-256/384/512 only, on the software SHA code.
  - `gpio_pad_select_gpio()` was removed in IDF 6.0; use
    `esp_rom_gpio_pad_select_gpio()` there.
  - tinycbor: the IDF 6.x toolchain headers already define
    `unreachable()`; downgrade the macro-redefinition error for that
    third-party component.
  - Bump zorxx/neopixel 1.0.10 -> 1.2.0 (1.0.10 includes
    `driver/i2s_std.h`, which moved in IDF 6.x).
- `dependencies.lock` regenerated for IDF 6.1.1 (neopixel 1.2.0;
  esp_tinyusb 1.7.6~2 and tinyusb 0.21.0~6 unchanged).
- board_gnpe.c: include the SDK `signal.h` by path; plain `"signal.h"`
  resolves to the IDF libc header on IDF 6.x and fails to compile.
- Real-device boot/authentication not yet confirmed for this build.

## v0.1.3 - 2026-12-29

- Update the upstream base from Pico Fido v8.0
  (`6ffcb81191c7f4e44337e0eaecc788ba6db03b75`) to v8.4
  (`5410ea25a26a68a2752a149b009b40417c964785`, released 2026-12-28).
  This picks up the upstream security fixes published as GHSA
  advisories after v8.0 (PIN token scope/expiration, backup restore
  authorization, user-presence enforcement, OATH validation/rename,
  ClientPIN pinHashEnc length, and others) plus FIDO 2.3, Pico Vault,
  and ML-DSA/ML-KEM support. The binary hash changes.
- Rebase `patches/pico-fido-gnpe.patch` onto v8.4 (the CMakeLists
  context moved; the cbor.c activity hook applied unchanged). The
  WebUSB-removal patch for pico-keys-sdk applied unchanged.
- Upstream moved `sdkconfig.defaults` into
  `pico-keys-sdk/config/esp32/sdkconfig.defaults`, and IDF reads that
  file directly, so `build.sh` now appends the reproducible-build
  settings there instead of the project root (appending to the root
  file was silently ignored). Also keep
  `CONFIG_MBEDTLS_ROM_MD5` off, as v8.0's defaults did.
- LCD: while the authenticator waits for a physical button press
  (user presence), show a full-screen "ボタン押して！" prompt.
  Driven by the SDK's `SIGNAL_USER_PRESENCE_*` signals; the prompt
  clears on completion, cancellation, or timeout. Note the button
  wait itself is still opt-in upstream (phy `up_btn` configuration,
  per-credential button requirement, or a `FORCE_BUTTON_WAIT` build);
  this change only adds the display.
- ESP-IDF stays pinned to v5.5.1. Building with v6.1.1 was tried and
  fails in the pico-keys-sdk mbedtls component, which hardcodes the
  IDF 5.x mbedtls port layout (`port/md/esp_md.c`,
  `port/aes/dma/esp_aes.c`, `port/sha/core/esp_sha*.c`); IDF 6.x
  moved/removed those (PSA-driver layout). Updating the IDF pin is
  separate work; the hash will change when it happens.
- Reproducibility: one local build embedded "-128-NOTFOUND" as the
  IDF version in the bootloader descriptor because the local IDF tree
  had no `version.txt` and `git describe` flaked under load, changing
  the hash. `build.sh` now writes the pinned `version.txt` if it is
  missing (official tarballs/containers ship it). Two consecutive
  clean builds then produced identical hashes.
- Default USB ID remains the pid.codes Test PID 1209:0001 (private
  testing only, not redistributable).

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
