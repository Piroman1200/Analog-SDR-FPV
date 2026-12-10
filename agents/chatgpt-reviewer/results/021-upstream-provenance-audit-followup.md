# UP-001 follow-up — compiler closure and published APK distribution

- **Status:** PARTIAL. The pinned Kestrel include-closure and vendor-file notice audit is complete for the active CMake configuration. The LGPL-2.1 static-link release gate remains unresolved because the published APK bytes and the sufficiency of the delivered source/relink materials have not been verified.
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

The exact source tag and submodule pins are publicly available. However, the APK bytes were not downloaded or inspected, and it has not been established whether the source and build materials available with the release satisfy LGPL-2.1 §6 for a recipient wishing to modify libusb and relink the application. This is an unresolved evidence/release gate, **not** a finding of non-compliance or legal advice.

## CI evidence

- PR: https://github.com/Piroman1200/Analog-SDR-FPV/pull/62
- Workflow run: https://github.com/Piroman1200/Analog-SDR-FPV/actions/runs/48616683198
- Artifact: `kestrel-compiler-include-audit` (artifact ID `16437933368`; raw compiler trace, combined closure, separate 125-file HALBB and 75-file HALRF closures, and 55 compiled translation units; retention is 30 days).
- Both Kestrel object targets compiled successfully. The run's separate Android test job was cancelled by a subsequent branch update; this audit job itself completed successfully.

## Remaining work

1. Obtain and inspect the exact published `v0.1.1` APK; confirm its native library contents and build provenance.
2. Determine whether the public source tree, submodule sources, and build instructions delivered alongside the APK satisfy LGPL-2.1 §6, including permissions and practical relinking. If not, provide the missing relinkable materials or use another compliant mechanism.
3. Keep UP-001 PARTIAL until the LGPL distribution question is evidenced. Do not infer non-compliance solely from the absence of a separate relink-kit asset.

No application behavior or dependency pin was changed by this follow-up.
