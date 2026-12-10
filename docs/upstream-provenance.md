# Upstream provenance and licensing register

This register records the source lineage, immutable revisions and redistributed components verified for the current `main` tree. It distinguishes imported source from dependencies and assets. A repository relationship or README credit alone is not treated as proof of the provenance of every file.

## Project baseline and license

### Auburn/fpvDROID
- Repository: https://github.com/Auburn/fpvDROID
- Fork: https://github.com/Piroman1200/Analog-SDR-FPV
- Fork point: `565a8b6ad10153a449c812ff7667cf59475958c5` (2026-12-09).
- Role: inherited Android application, native radio/DSP code and project history.
- The fork's root `LICENSE` is the canonical GNU GPL version 2 text. Its blob is identical to kepyur's `LICENSE` blob (`1f963da0d1ca40ea60730c03befcbbc6771740c3`). The README declares the application/project source as `GPL-2.0-only`; the earlier note in this file claiming that the root license was missing is superseded by PR #22.
- The source lineage is not a blanket license for every separate dependency or asset. Use the component entries below and retain their own notices.

### gilankpam/kepyur
- Repository: https://github.com/gilankpam/kepyur
- Merge-base with the fpvDROID history: `eb0169fdcf73aea1a1363a5a7cc9d9e962942c8c`.
- At that merge-base, the README already declared `GPL-2.0`. The upstream `LICENSE` was added in commit `2cef29216dfdeafba510336e1cdebe052e5902cc`; inspected license blob: `1f963da0d1ca40ea60730c03befcbbc6771740c3`.
- Role: inherited decoder, DSP, radio and Android baseline. The HDZero decoder under `native/dsp/hdz/` is identified by the project README/development notes as kepyur's decoder. Preserve upstream notices when modifying inherited files.

## Imported/adapted source

### Play RX
- Repository: https://github.com/scerstt/PlayRX
- License: repository `LICENSE` is GNU GPL version 2.
- Verified source snapshots relevant to the imports:
  - `82eda4135b8317de9e7e79cd3eaf7e42749c6938` (2026-11-18): contains `patches/kepyur-0001-comb-luma.patch` through `kepyur-0004-smooth-lines.patch`, `patches/devourer-0001-windows-usb.patch`, and `tools/gen_testsignal.cpp`.
  - `8e7a3c02c07c98e503843f12e517a6e59a6df56c` (2026-11-19): contains `patches/wifi-sdr-0001-windows.patch` and the contemporaneous radio/adapters implementation.
- fpvDROID importing commits:
  - `da6c4f34bc2bffa8dfee1501ce58ba74814b9f22`: picture-processing port in `native/dsp/video.cpp` / `video.h`, plus the synthetic signal tool.
  - `79d7afa56891b7297b2fef47342b3778f1c60a75`: diversity, off-centre tuning and stream changes; also introduces the submodule patch workflow.
- `patches/README.md` distinguishes Play RX-derived changes from additional fpvDROID-specific changes. The importing commit messages identify Play RX but do not record one upstream SHA for every adapted hunk. The two source snapshots above anchor the relevant upstream patch/code state; do not claim a line-for-line source mapping where the import history does not prove one.

### FPVDesktopWiFiReceiver
- Original repository attribution: https://github.com/Pwn3dP4nd4/FPVDesktopWiFiReceiver (the repository was subsequently renamed to https://github.com/Pwn3dP4nd4/FPV-PitScope).
- License: root `LICENSE` is GNU GPL version 2.
- Source revision: `70c14afc5994e9f8565a760ec6ef94fcdd706162` (2026-11-22), which contains `src/kp_ext/digital_scan.cpp` and `test/digital_scan_test.cpp`.
- fpvDROID importing commit: `658301e60622472e9eba9019b43535d384aaa121`. It identifies the source paths and the upstream detector/test PRs. The ported paths are `native/dsp/digital.cpp` / `digital.h`, `native/tests/digital_tests.cpp` and `native/tools/digital_tx.h`.
- The detector and test/fixture adaptations remain GPL-derived; retain this attribution.

## Pinned submodules

| Component | Repository / configured URL | Exact pin in this tree | License evidence and notes |
|---|---|---|---|
| wifi-sdr | `gilankpam/wifi-sdr` (fork of `snokvist/wifi-sdr`) | `third_party/wifi-sdr`: `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`; `.gitmodules` tracks branch `kepyur-base` | Pinned README says `src/` and `tools/` are GPL-2.0-only. The README says vendor firmware/driver files are extracted locally and are not committed. |
| devourer | `snokvist/devourer` (fork of `OpenIPC/devourer`), nested at `third_party/wifi-sdr/external/devourer` | `80f0284f5916e0945c3d0e4dbea77c25d699ab0f` (the gitlink in the pinned wifi-sdr tree) | The exact commit resolves in both `snokvist/devourer` and `OpenIPC/devourer` to tree `86c935f1f4c2a6d6e922bfddb621059e89342722`; its root `LICENSE` is GNU GPL version 2. The 51 CMake-selected Kestrel vendor C sources were re-fetched at this pin; three carry explicit BSD-3-Clause notices. All 201 vendor headers were also individually classified: 198 carry GPLv2 boilerplate and three carry BSD-3-Clause notices. The exact recursive header include closure remains to be recorded; see `THIRD_PARTY_NOTICES.md` and the UP-001 report. **Do not use the former `f46c28a7...` value**: that is an OpenIPC/devourer commit, not the nested gitlink currently pinned here. |

| libusb | `https://github.com/libusb/libusb.git` | `third_party/libusb`: `15a7ebb4d426c5ce196684347d2b7cafad862626` | Version 1.0.29; upstream `COPYING` is LGPL-2.1 and remains in the submodule. `native/cmake/libusb_android.cmake` builds it as `usb-1.0-static`; `native/CMakeLists.txt` links that static target into `devourer` for Android (radio enabled by default). The inspected Android workflow builds and publishes APKs (`main-latest` on pushes to main and draft versioned releases); it does not publish relinkable object files or a relink kit. The workflow's actual APK contents and any separate delivery mechanism were not inspected, so LGPL-2.1 static-link compliance remains BLOCKED pending release-artifact and distribution review. |

**Reproducibility correction (2026-12-10):** the earlier failed commit lookup used a malformed SHA (one missing `d` in `...d0e4dbea...`). The exact pinned object resolves in the advertised repository and in the OpenIPC fork; the root GPLv2 LICENSE and source tree have been re-fetched at the immutable pin. The remaining UP-001 blocker is the exact recursive Kestrel include closure, not access to the commit or vendor-file notice classification.

The nested devourer pin is read from the git tree of the exact wifi-sdr gitlink above, not from a moving branch or current upstream default branch. The nested repository's `.gitmodules` URL is `https://github.com/snokvist/devourer`.

## Bundled assets

### HDZero OSD font
- Fork path: `android/app/src/main/assets/osd/BTFL_000.bmp`.
- Upstream path: `hd-zero/hdzero-goggle:mkapp/app/resource/OSD/FC/BTFL_000.bmp`.
- The fork blob SHA `1db263fb2966424543ee58f2280b35cc1f76e3f0` matches both the HDZero upstream file and the kepyur copy, confirming that this bitmap is unmodified.
- License: MIT; the full notice is reproduced in `THIRD_PARTY_NOTICES.md`.

### coi-serviceworker
- Fork paths: `web/site/coi-serviceworker.js` and `web/site/coi-serviceworker.LICENSE`.
- Upstream: https://github.com/gzuidhof/coi-serviceworker
- Exact source revision: `6229991f4651cdfc5ec755599680547a9c3bd9f2` (v0.1.7); the JavaScript blob SHA matches the fork's file (`72cc646784292087f7a5226fd49c18ce55d689b0).
- License: MIT; the adjacent license file matches the upstream MIT license text.

## Build/test dependencies and remaining limits

- `android/app/build.gradle.kts` declares JUnit 4.13.2, Robolectric 4.17 and an Android framework test artifact only under test configurations. Android Gradle Plugin and Kotlin are build plugins. No runtime Maven dependency is declared in that file; this does not replace checking the resolved dependency graph for a release build.
- **LGPL release gate (verified workflow scope):** `.github/workflows/android.yml` builds and signs `app-release.apk` on every push to `main`, publishes it as the rolling `main-latest` pre-release, and creates a draft versioned release when `versionName` changes. `README.md` directs users to download those APKs. The inspected workflow attaches APKs only; it has no step to publish relinkable object files, and the inspected build/release files contain no relink instructions. Check whether a separate delivery mechanism exists and inspect a real published APK before deciding compliance.
- This is a source/provenance audit, not legal advice or a byte-for-byte audit of every historical blob. Re-audit when submodule gitlinks, patches, bundled assets or build dependencies change.

## Rules for future reuse

For each new third-party component, record its canonical repository, exact immutable commit/release, source paths, license text, modifications and required notices. Preserve copyright headers and upstream license files. Distinguish original work, verbatim reuse, adaptations and research influence. If license or provenance is unclear, stop code reuse and report BLOCKED rather than guessing.
