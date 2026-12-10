# TASK UP-001 — Upstream and dependency provenance audit

- **STATUS:** PARTIAL — core provenance corrections are documented, but the file-level Realtek Kestrel HAL inventory is a release/provenance blocker; the audit is not complete.
- **TARGET:** `Piroman1200/Analog-SDR-FPV`, `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **TASK OWNER:** ChatGPT Reviewer
- **AUDIT DATE:** 2026-12-09

## FINDINGS

### 1. Incorrect nested devourer pin in the notices — MEDIUM
- `.gitmodules` points `third_party/wifi-sdr` to `gilankpam/wifi-sdr`, branch `kepyur-base`; the main tree pins it at `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`.
- The recursive git tree at that exact wifi-sdr commit records `external/devourer` as `80f0284f5916e0945c3d0e4dbea77c25d699ab0f`.
- The old notice recorded `f46c28a7d254edbb08a32cf63073c0cde2224964`, which is an OpenIPC/devourer commit, not the nested gitlink in the current pin.
- The actual nested remote is `snokvist/devourer`, a fork of `OpenIPC/devourer`; the pinned LICENSE is GPL version 2.
- **Correction:** updated `THIRD_PARTY_NOTICES.md` and `docs/upstream-provenance.md` to use the exact nested gitlink and describe the fork relationship.

### 2. Stale provenance register contradicted the current license state — MEDIUM
- The previous `docs/upstream-provenance.md` still said the fork had no root license and required the legal basis to be established.
- The current root `LICENSE` is present and its blob SHA equals kepyur's GPLv2 LICENSE blob `1f963da0d1ca40ea60730c03befcbbc6771740c3`. The current README declares `GPL-2.0-only`; the relevant merge-base README already declared GPL-2.0.
- PR #22 added the root license and updated notices. This task did not reopen that resolved GPL blocker.
- **Correction:** replaced the stale warning with the verified current lineage and clarified that separate components retain their own licenses.

### 3. Source paths and immutable references now recorded — LOW
- Play RX: importing commits `da6c4f3...` and `79d7afa...`; relevant upstream snapshots `82eda413...` (decoder patches/tools) and `8e7a3c0...` (wifi-sdr patch and radio/adapters state). The import commits do not identify one upstream SHA for every adapted hunk, so the register explicitly avoids claiming exact line-by-line mapping.
- FPVDesktopWiFiReceiver: importing commit `658301e...`; upstream source/test paths `src/kp_ext/digital_scan.cpp` and `test/digital_scan_test.cpp`; upstream commit `70c14afc...` includes both paths and is GPLv2.
- HDZero OSD bitmap: fork blob SHA `1db263fb2966424543ee58f2280b35cc1f76e3f0` matches the upstream HDZero bitmap and kepyur copy, confirming the asset is unchanged and MIT-noticed.
- coi-serviceworker: file is v0.1.7 from upstream commit `6229991f...`; its file blob matches exactly and the adjacent MIT license is retained.

### 4. LGPL static-link distribution check remains — MEDIUM FOLLOW-UP
- `third_party/libusb` is pinned at `15a7ebb4d426c5ce196684347d2b7cafad862626`, version 1.0.29, with LGPL-2.1 `COPYING`.
- `native/cmake/libusb_android.cmake` builds `usb-1.0-static`; `native/CMakeLists.txt` links it into devourer for Android.
- This audit did not inspect released APK contents or the binary/source delivery process. Verify that the published distribution meets the applicable LGPL-2.1 static-link/relinking requirements. This is a compliance check, not a finding of non-compliance.

### 5. Vendored Realtek Kestrel HAL file-level inventory — BLOCKING FOLLOW-UP
- The pinned devourer CMake enables both `DEVOURER_KESTREL_8852B` and `DEVOURER_KESTREL_8852C` by default, then compiles the common `hal/halbb/g6/vendor/*.c` and `hal/halrf/g6/vendor/*.c` sets plus the 8852B and 8852C backend directories when those options are enabled.
- The recursive tree at the exact nested gitlink contains 51 vendor C source files and 201 vendor headers in those directories. The two Kestrel object libraries also compile four local glue/helper C files. The 8852B/8852C source files and their included headers therefore need a file-level notice inventory; sampling a few headers is not sufficient.
- Sampled files already demonstrate mixed notices: GPLv2 headers occur alongside at least one explicit `SPDX-License-Identifier: BSD-3-Clause` file. Do not infer a single license for the whole vendor subtree from the root devourer LICENSE.
- **Required before marking UP-001 complete:** enumerate the actual CMake-selected common + 8852B + 8852C C sources, trace the included headers/source snapshots where possible, record each file's SPDX/header/copyright notice family, and preserve distinct BSD-3-Clause notice text in `THIRD_PARTY_NOTICES.md`. This is a provenance/documentation blocker, not a finding of incompatibility or non-compliance.

### 5. Gradle dependencies are test/build scoped in the inspected app configuration — LOW
- `android/app/build.gradle.kts` declares JUnit 4.13.2, Robolectric 4.17 and an Android framework artifact under test configurations; Android Gradle Plugin and Kotlin are build plugins.
- No runtime Maven dependency is declared in that file. A resolved release dependency graph was not generated as part of this source-only audit.

## IMPLEMENTATION

- Corrected the nested devourer pin in `THIRD_PARTY_NOTICES.md`.
- Rewrote stale portions of `docs/upstream-provenance.md` and added exact submodule pins, source paths, import commits, asset hashes and the LGPL static-link follow-up.
- Expanded `THIRD_PARTY_NOTICES.md` with FPVDesktop source/test paths and upstream revision, Play RX provenance anchors, the correct devourer gitlink, and coi-serviceworker v0.1.7 provenance.
- No application source, build scripts, binary assets or submodule gitlinks were changed.

## TESTS

- Read the current `main` git tree and exact submodule gitlinks.
- Read `.gitmodules`, the pinned wifi-sdr README and nested `.gitmodules`; verified the nested devourer gitlink from the pinned wifi-sdr tree.
- Checked the pinned devourer GPLv2 LICENSE and libusb LGPL-2.1 COPYING.
- Compared blob SHAs for the HDZero OSD bitmap and coi-serviceworker v0.1.7 against their upstream revisions.
- Inspected importing commit metadata and upstream commit trees for Play RX and FPVDesktopWiFiReceiver.
- Documentation-only audit. No application build, test suite, APK inspection or hardware test was run.

## CONCERNS

- This is not legal advice and does not establish compliance of every historical source blob or released binary.
- The Play RX import commits do not embed an immutable upstream SHA for every adapted hunk; the documented snapshots are provenance anchors, not a claim that every patch line is byte-identical.
- The vendored Realtek Kestrel HAL file-level source/header inventory remains blocking for audit completion.\n- The LGPL-2.1 static-link distribution check remains a separate release-process follow-up.

## HANDOFF

- Branch: `agent/UP-001-provenance-audit`
- Files: `docs/upstream-provenance.md`, `THIRD_PARTY_NOTICES.md`, `agents/chatgpt-reviewer/results/020-upstream-provenance-audit.md`
- No application behavior or dependency pin changed.
