# UP-001 follow-up — compiler closure and published APK distribution

- **Status:** PARTIAL — Kestrel include closure complete; Android LGPL shared-library implementation added, pending CI verification on the updated PR head and a fork-built release APK.
- **Repository:** `Piroman1200/Analog-SDR-FPV`
- **Main base:** `185a6c5e118e1e73f0c373c7efa8750eeb27a976`
- **Nested devourer pin:** `snokvist/devourer@80f0284f5916e0945c3d0e4dbea77c25d699ab0f`
- **Audit date:** 2026-12-10

## Kestrel compiler-resolved include closure

Added a CI job in PR #62 that checks out recursive submodules, configures the exact pinned devourer CMake project with both `DEVOURER_KESTREL_8852B=ON` and `DEVOURER_KESTREL_8852C=ON`, and compiles the `kestrel_halbb` and `kestrel_halrf` object targets with GCC `-H` include tracing.

The configure and both object-target builds succeeded. The compiler evidence shows:

- **55 compiled C translation units:** 51 CMake-selected vendor C files plus four local glue/helper C files.
- **191 unique repository-local included files** in the union of both targets: 184 vendor headers and seven local shim/glue headers.
- **HALBB closure:** 125 files (120 vendor HALBB headers + five local shim/glue headers).
- **HALRF closure:** 75 files (64 vendor HALRF headers + five shared HALBB vendor headers + six local shim/glue headers).
- Nine entries are shared between the two per-target closures.

### License classification

The 51 compiled vendor C files have 48 Realtek GPLv2 boilerplate notices and three explicit BSD-3-Clause notices:

- `hal/halbb/g6/vendor/halbb_dig.c`
- `hal/halbb/g6/vendor/halbb_math_lib.c`
- `hal/halbb/g6/vendor/halbb_8852b/halbb_8852b_api.c`

Of the 184 vendor headers in the compiler-resolved union, 181 carry Realtek GPLv2 boilerplate and three carry BSD-3-Clause notices:

- `hal/halbb/g6/vendor/halbb_ic_hw_info.h`
- `hal/halbb/g6/vendor/halbb_spatial_reuse.h`
- `hal/halbb/g6/vendor/halbb_spatial_reuse_ex.h`

All three BSD-3-Clause headers are compiler-reachable. The full vendor header population (201 files) was individually classified earlier: 198 GPLv2 and three BSD-3-Clause. The remaining 17 headers are not in the active compiler-resolved closure for these targets.

The seven non-vendor headers are:

- `hal/halbb/g6/kestrel_halbb_glue.h` — devourer root GPLv2
- `hal/halbb/g6/shim/hal_general_def.h` — explicit Realtek GPLv2 boilerplate
- `hal/halbb/g6/shim/halbb_bridge.h` — devourer root GPLv2
- `hal/halbb/g6/shim/rtw_general_def.h` — explicit Realtek GPLv2 boilerplate
- `hal/halbb/hal_headers_le.h` — devourer root GPLv2
- `hal/halrf/g6/kestrel_halrf_glue.h` — devourer root GPLv2
- `hal/halrf/hal_headers_le.h` — devourer root GPLv2

The four compiled local C files are also covered by devourer's root GPLv2 license:

- `hal/halbb/g6/kestrel_halbb_glue.c`
- `hal/halbb/g6/kestrel_halbb_helpers.c`
- `hal/halrf/g6/kestrel_halrf_glue.c`
- `hal/halrf/g6/kestrel_halrf_helpers.c`

Raw-data tables are contained in vendor `.h` files and therefore appear in the compiler trace. No separate raw-data file population was found in the pinned vendor roots.

The compiler closure requirement is complete for the pinned CMake configuration. This does not claim that every possible Kestrel configuration or every historical revision has the same include closure.

## LGPL-2.1 Android distribution follow-up

The fork README directs users to `Auburn/fpvDROID` for the latest release and `main-latest`; checking only the fork's own empty Releases list was therefore incomplete.

Upstream published `v0.1.1` at commit `b31d68b2406f2c9a052073e949aae4739627be82`. Release metadata lists one APK asset, `fpvdroid.apk` (6,992,819 bytes; SHA-256 `2191b85c5ebb4970db8faa43bb4e562ace732a029637afb0d804c655842fe725`). The upstream `main-latest` release also lists only an APK. The upstream Android workflow compiles libusb as a static library and publishes APKs; no relinkable object files or relink kit are attached to either release. `docs/development.md` documents building/signing but not recipient relinking.

The exact upstream APK bytes were not inspected. Those upstream binaries predate the fork's new shared-library build and are not evidence of the fork's distribution mechanism. The fork README has been redirected to this repository's own release page. The Android build now produces a separately packaged `libusb-1.0.so`; CI verifies that `libfpvdroid.so` has a dynamic dependency on it. The development guide documents modifying the interface-compatible libusb source and rebuilding/re-signing the app. This is the intended LGPL-2.1 §6(b) mechanism, subject to successful CI and verification of an actual fork-built release APK; it is not a legal opinion.

## CI evidence

- PR: https://github.com/Piroman1200/Analog-SDR-FPV/pull/62
- Workflow run: https://github.com/Piroman1200/Analog-SDR-FPV/actions/runs/48616683198
- Artifact: `kestrel-compiler-include-audit` (artifact ID `16437933368`; raw compiler trace, combined closure, separate 125-file HALBB and 75-file HALRF closures, and 55 compiled translation units; retention is 30 days).
- Both Kestrel object targets compiled successfully. The run's separate Android test job was cancelled by a subsequent branch update; this audit job itself completed successfully.

## Remaining work

1. Confirm the updated Android CI passes and the debug APK contains `libusb-1.0.so` separately, with `libfpvdroid.so` depending on it.
2. Build and inspect a fork-owned release APK after the change; verify the shared object is present for every supported ABI and that the app loads it on a device.
3. Keep UP-001 PARTIAL until those checks pass. Historical Auburn/fpvDROID APKs are separate upstream distributions and are not certified by this fork's change.

No application feature behavior or dependency pin was changed. The Android native dependency linkage was changed from static to shared for LGPL relinking.
