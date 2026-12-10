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
- The actual nested remote is `snokvist/devourer`, a fork of `OpenIPC/devourer`. An earlier inspection recorded the pinned LICENSE as GPL version 2, but the exact object is now unavailable from the advertised remote; treat that license observation as provisional pending reproducible re-fetch (see the reproducibility blocker below).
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

### 5. Vendored Realtek Kestrel HAL file-level inventory — PARTIAL; header closure remains open
- At the exact nested gitlink `snokvist/devourer@80f0284f5916e0945c3d0e4dbea77c25d699ab0f`, the pinned `CMakeLists.txt` has both `DEVOURER_KESTREL_8852B` and `DEVOURER_KESTREL_8852C` default ON (lines 33–34). The Kestrel object targets use the common HALBB/HALRF source globs and append the 8852B and 8852C backend globs (lines 549–565); the two targets additionally compile four local glue/helper C files (lines 568–618).
- **New reproducibility blocker (2026-12-10):** the parent `snokvist/wifi-sdr@6b70d2275b29afbd179b0bceaecba2c1c16db2b4` still contains this exact `external/devourer` gitlink, but GitHub's canonical `snokvist/devourer` API currently returns `No commit found for SHA` for `80f0284f5916e0945c3d0e4bea77c25d699ab0f`; the raw-file endpoint also cannot resolve it. Therefore the source inventory below reflects earlier inspection notes, but this pass cannot independently re-fetch the pinned tree or reproduce the claimed CMake/include analysis. Do not silently substitute a moving branch or a different upstream commit. The owner must restore the object or provide a verifiable immutable archive before this part can be closed.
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
- Checked the headers corresponding to the three BSD-marked C files: `halbb_dig.h`, `halbb_math_lib.h`, and `halbb_8852b/halbb_8852b_api.h` carry Realtek GPLv2 boilerplate, not BSD headers. This confirms that source and header notices must be tracked independently; it does not establish the license of every other transitive header.
- The exact vendor tree contains 201 `.h` files under the two vendor roots. This is a directory population count, **not** a claim that all 201 are included by the Kestrel build. The four local glue/helper C files are also separate from the vendor source globs and do not carry the same vendor file headers.
- **Notice correction committed:** `THIRD_PARTY_NOTICES.md` now names all three BSD-marked source paths and reproduces the Realtek BSD-3-Clause notice (copyright 2021) for source/binary redistribution.
- **Still required before marking UP-001 complete:** establish the actual transitive include closure for both Kestrel object targets (including the glue entry points), classify the included headers by their own notices, and check any included raw-data/header files that carry separate provenance or license notices. Do not infer header licensing from the nearest C file or the root devourer LICENSE.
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
- Read `.gitmodules`, the pinned wifi-sdr README and nested `.gitmodules`; verified the nested devourer gitlink from the pinned wifi-sdr tree.
- Checked the pinned devourer GPLv2 LICENSE and libusb LGPL-2.1 COPYING.
- Compared blob SHAs for the HDZero OSD bitmap and coi-serviceworker v0.1.7 against their upstream revisions.
- Inspected importing commit metadata and upstream commit trees for Play RX and FPVDesktopWiFiReceiver.
- Documentation-only audit. No application build, test suite, APK inspection or hardware test was run.

## CONCERNS

- This is not legal advice and does not establish compliance of every historical source blob or released binary.
- The Play RX import commits do not embed an immutable upstream SHA for every adapted hunk; the documented snapshots are provenance anchors, not a claim that every patch line is byte-identical.
- The 51-file vendor C-source inventory and three-file BSD notice correction are complete; the actual transitive Kestrel header include closure and per-header notice check remain blocking.
- The LGPL-2.1 static-link distribution check remains a separate release-process follow-up.

## HANDOFF

- Branch: `agent/UP-001-provenance-audit`
- Files: `docs/upstream-provenance.md`, `THIRD_PARTY_NOTICES.md`, `agents/chatgpt-reviewer/results/020-upstream-provenance-audit.md`
- No application behavior or dependency pin changed.
