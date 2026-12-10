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
- The actual nested remote is `snokvist/devourer`, a fork of `OpenIPC/devourer`. The exact commit is now independently retrievable from both `snokvist/devourer` and `OpenIPC/devourer`; its tree is `86c935f1f4c2a6d6e922bfddb621059e89342722`, and its root `LICENSE` is GNU GPL version 2. The earlier failed lookup used a malformed SHA (one missing `d` in `...d0e4dbea...`), not an unavailable upstream object.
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

### 4. LGPL static-link distribution check — concrete release-process gap; compliance still BLOCKED
- `third_party/libusb` is pinned at `15a7ebb4d426c5ce196684347d2b7cafad862626` (1.0.29); its retained upstream `COPYING` identifies GNU LGPL version 2.1.
- `native/cmake/libusb_android.cmake` creates `usb-1.0-static` from libusb source files. `native/CMakeLists.txt` links that static target into `devourer` for Android; `FPVDROID_RADIO` defaults ON.
- `android/app/build.gradle.kts` builds the Android `fpvdroid` target. `.github/workflows/android.yml` builds and signs `app-release.apk` on pushes to `main`, publishes the APK as rolling `main-latest`, and creates a draft versioned release when the app version changes. `README.md` directs users to those APK downloads.
- The inspected workflow publishes APK files only. It has no step to publish relinkable object files or a relink kit, and the inspected build/release documentation does not explain how a recipient can relink the application with a modified libusb. The public source tree and retained `COPYING` are useful but do not, by themselves, establish that the APK distribution supplies the materials and permissions required for the chosen static-link arrangement.
- **Not established:** actual contents of a published APK, whether object files or relink instructions are delivered elsewhere, whether the combined work's terms and reverse-engineering permissions are properly documented, or whether a compliant shared-library alternative is used. No APK was downloaded or inspected in this audit.
- **Required release gate:** inspect one exact published APK and its release page; trace all distribution channels; either provide the applicable LGPL notices plus the necessary relinkable object files and instructions for that exact build, or document and verify another LGPL-2.1-compliant mechanism. This is a concrete gap in the inspected workflow, not a final finding of non-compliance or legal advice.

### 5. Vendored Realtek Kestrel HAL file-level inventory — PARTIAL; header closure remains open
- At the exact nested gitlink `snokvist/devourer@80f0284f5916e0945c3d0e4dbea77c25d699ab0f`, the pinned `CMakeLists.txt` has both `DEVOURER_KESTREL_8852B` and `DEVOURER_KESTREL_8852C` default ON (lines 33–34). The Kestrel object targets use the common HALBB/HALRF source globs and append the 8852B and 8852C backend globs (lines 549–565); the two targets additionally compile four local glue/helper C files (lines 568–618).
- **Reproducibility correction (2026-12-10):** the exact `external/devourer` gitlink resolves successfully at `snokvist/devourer@80f0284f5916e0945c3d0e4dbea77c25d699ab0f` and `OpenIPC/devourer` to the same commit/tree. The prior `No commit found` observation was caused by a malformed SHA in the request, not by an unavailable object. The pinned CMake, tree and root GPLv2 LICENSE have now been re-fetched. No moving branch was substituted.
- Enumerated all **51 CMake-selected vendor C files** in the common + 8852B + 8852C sets and inspected their file headers. **48 carry Realtek GPLv2 boilerplate; three explicitly declare BSD-3-Clause**:
  - `hal/halbb/g6/vendor/halbb_dig.c`
  - `hal/halbb/g6/vendor/halbb_math_lib.c`
  - `hal/halbb/g6/vendor/halbb_8852b/halbb_8852b_api.c`

Per-file C-source notice inventory (all paths below are under `hal/`):

| CMake-selected source path | Observed file notice |
|---|---|
| `halbb/g6/vendor/halbb_api.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_cfo_trk.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_ch_info.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_dig.c` | BSD-3-Clause |
| `halbb/g6/vendor/halbb_edcca.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_env_mntr.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_hw_cfg.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_init.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_interface.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_math_lib.c` | BSD-3-Clause |
| `halbb/g6/vendor/halbb_physts.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_pmac_setting.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852b/halbb_8852b.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852b/halbb_8852b_api.c` | BSD-3-Clause |
| `halbb/g6/vendor/halbb_8852b/halbb_hwimg_8852b.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852b/halbb_reg_cfg_8852b.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852c/halbb_8852c.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852c/halbb_8852c_api.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852c/halbb_hwimg_8852c.c` | GPLv2 boilerplate |
| `halbb/g6/vendor/halbb_8852c/halbb_reg_cfg_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_api.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_hw_cfg.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_init.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_interface.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_iqk.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_pmac.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_8852b_api.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_dack_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_dpk_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_efuse_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_hwimg_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_iqk_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_kfree_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_ops_rtl8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_reg_cfg_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_tssi_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852b/halrf_txgapk_8852b.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_8852c_api.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_dack_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_dpk_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_efuse_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_hwimg_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_iqk_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_kfree_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_ops_rtl8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_reg_cfg_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_tssi_8852c.c` | GPLv2 boilerplate |
| `halrf/g6/vendor/halrf_8852c/halrf_txgapk_8852c.c` | GPLv2 boilerplate |

- **Build-configuration trace (verified against the pinned CMakeLists.txt):** both `DEVOURER_KESTREL_8852B` and `DEVOURER_KESTREL_8852C` default to ON. The Kestrel CMake block adds the common HALBB/HALRF `*.c` globs and, under those two options, the respective `halbb_8852b/*.c` / `halrf_8852b/*.c` and `halbb_8852c/*.c` / `halrf_8852c/*.c` globs. It defines `CONFIG_RTL8852B=1` plus `BB_8852B_SUPPORT=1` for HALBB and `RF_8852B_SUPPORT=1` for HALRF; likewise `CONFIG_RTL8852C=1`, `BB_8852C_SUPPORT=1` and `RF_8852C_SUPPORT=1` for the 8852C backend. The target also sets `PLATFOM_IS_LITTLE_ENDIAN=1`; HALRF additionally sets `KESTREL_HALRF_PRESENT=1`.
- The 51 vendor C sources enter through `halbb_precomp.h` or `halrf_precomp.h`; the four local glue/helper C sources are separate CMake inputs to the two object libraries. The BB precomp header includes its common HALBB header set and, with the actual B/C definitions above, both conditional 8852B and 8852C groups. The RF precomp header maps `CONFIG_RTL8852B/C` to `RF_8852B/C_SUPPORT` and includes both corresponding RF groups plus its common HALRF header set. Both precomp headers enter the shim via `../../hal_headers_le.h`; HALRF's shim delegates to `hal/halbb/hal_headers_le.h`. This establishes the active top-level precomp include groups, not yet the recursive closure of includes nested inside every selected header.
- Re-fetched and inspected the complete 201-header population under the pinned `halbb` and `halrf` vendor roots. **198 headers carry Realtek GPLv2 boilerplate; three carry explicit BSD-3-Clause notices:** `halbb_ic_hw_info.h`, `halbb_spatial_reuse.h`, and `halbb_spatial_reuse_ex.h` (all under `hal/halbb/g6/vendor/`). These three are unconditional direct includes in `halbb_precomp.h` (lines 34, 215 and 216), which is included by the Kestrel HALBB glue and helper translation units; they are therefore compiler-reachable. The earlier assumption that the three headers corresponding to BSD-marked C files were the only relevant header checks was incomplete. All 201 vendor headers have now been individually classified, independent of the still-open recursive include graph.
- The exact pinned vendor tree contains 201 `.h` files under the two vendor roots. This is a directory population count, **not** a claim that all 201 are included by the Kestrel build. The four local glue/helper C files are separate from the vendor source globs and are not part of the 51-file vendor C-source inventory.
- **Notice correction committed:** `THIRD_PARTY_NOTICES.md` now names all three BSD-marked C source paths and all three BSD-marked header paths, and reproduces the Realtek BSD-3-Clause notice (copyright 2021) for source/binary redistribution.
- **Still required before marking UP-001 complete:** establish the actual compiler-resolved transitive include closure for both Kestrel object targets (including glue entry points), so the exact reachable set can be recorded rather than the conservative 201-header vendor universe. The complete pinned vendor roots contain only 201 `.h` and 51 `.c` files (no separate raw-data file types); every vendor header has now been individually classified. Do not infer header licensing from the nearest C file or the root devourer LICENSE.
- This is a provenance/documentation blocker, not a finding of incompatibility or non-compliance.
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
- Read `.gitmodules`, the pinned wifi-sdr README and nested `.gitmodules`; verified the nested devourer gitlink from the pinned wifi-sdr tree. Re-fetched the exact devourer commit and tree from both advertised upstream and OpenIPC fork.
- Checked the pinned devourer GPLv2 LICENSE, all 201 vendor headers, all 51 CMake-selected vendor C files and libusb LGPL-2.1 COPYING.
- Compared blob SHAs for the HDZero OSD bitmap and coi-serviceworker v0.1.7 against their upstream revisions.
- Inspected importing commit metadata and upstream commit trees for Play RX and FPVDesktopWiFiReceiver.
- Documentation-only audit. No application build, test suite, APK inspection or hardware test was run.

## CONCERNS

- This is not legal advice and does not establish compliance of every historical source blob or released binary.
- The Play RX import commits do not embed an immutable upstream SHA for every adapted hunk; the documented snapshots are provenance anchors, not a claim that every patch line is byte-identical.
- The 51-file vendor C-source inventory and three BSD C-file notices have been re-fetched and revalidated. All 201 vendor headers are classified (198 GPLv2 boilerplate, three BSD-3-Clause); the exact recursive Kestrel include closure remains open.
- The Android release workflow was inspected: it publishes signed APKs but no relinkable object files or relink kit. This narrows the LGPL follow-up to checking actual release artifacts and any separate delivery mechanism; it does not by itself establish non-compliance.

## HANDOFF

- Branch: `agent/UP-001-provenance-audit`
- Files: `docs/upstream-provenance.md`, `THIRD_PARTY_NOTICES.md`, `agents/chatgpt-reviewer/results/020-upstream-provenance-audit.md`
- No application behavior or dependency pin changed.
