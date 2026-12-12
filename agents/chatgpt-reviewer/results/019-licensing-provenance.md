# LIC-001 — GPL-2.0 licensing and provenance audit

- **STATUS:** COMPLETE for the application/DSP code and declared dependencies reviewed below.
- **TARGET:** GNU GPL version 2 only (`GPL-2.0-only`).
- **AUDIT DATE:** 2026-12-09.
- **SCOPE:** source lineage from kepyur through fpvDROID to this fork; planned DSP work in `native/dsp/video.cpp`; imported DSP/radio code; current submodule pins and redistributed assets.

## Findings

### 1. Fork lineage and baseline license

- This repository is a fork of `Auburn/fpvDROID`; the current code baseline is the upstream commit
  `565a8b6ad10153a449c812ff7667cf59475958c5`.
- The fpvDROID history and kepyur history have merge base
  `eb0169fdcf73aea1a1363a5a7cc9d9e962942c8c`. GitHub's compare result reports fpvDROID
  `565a8b6` as 196 commits ahead of that base.
- The README at the exact merge-base commit already states
  `License: GPL-2.0 (wifi-sdr is GPL-2.0-only)`. Therefore the absence of a root `LICENSE`
  file in the fork was a missing license artifact, not evidence that the baseline had no declared
  license.
- kepyur maintainer Gilang added the full GPL version 2 text and third-party notices in
  `2cef29216dfdeafba510336e1cdebe052e5902cc` (2026-11-30). fpvDROID's README and
  `THIRD_PARTY_NOTICES.md` independently repeat the GPL-2.0 declaration.
- This fork's source tree is based on fpvDROID commit `565a8b6`; the subsequent commits on this
  fork's main branch are project/agent documentation changes.

### 2. DSP and radio source provenance

| Source group | Provenance evidence | License basis |
|---|---|---|
| Baseline decoder, including `native/dsp/video.cpp` and `video.h` | Present in kepyur history before fork base. File history shows initial decoder work in `78b5598ee0804851dfbf83c4e938fbe28890e004`; later baseline contribution `49912f2908b6587e18afd01f87f7988cf8ade288` (Pwn3dP4nd4, adaptive chroma comb) is already included before merge base. | The README at merge base `eb0169fd` declares GPL-2.0. |
| Play RX picture-processing adaptations | fpvDROID commit `da6c4f34bc2bffa8dfee1501ce58ba74814b9f22` explicitly says the picture-processing changes are ported from Play RX and identifies its GPL-2.0 license. | [scerstt/PlayRX](https://github.com/scerstt/PlayRX) has a GPL version 2 `LICENSE`; compatible with the project's GPL-2.0-only target. |
| Play RX radio/diversity/USB adaptations | fpvDROID commit `79d7afa56891b7297b2fef47342b3778f1c60a75` explicitly identifies Play RX (GPL-2.0), and documents the wifi-sdr/devourer patch adaptations. | GPL-2.0. |
| Digital signal detector | fpvDROID commit `658301e60622472e9eba9019b43535d384aaa121` identifies `native/dsp/digital.cpp` as ported from `src/kp_ext/digital_scan.cpp` in FPVDesktopWiFiReceiver and records GPL-2.0. | GPL-2.0 as recorded by the importing commit. Preserve the upstream attribution. |

The planned optional decoded-line callback in `native/dsp/video.cpp` is within the inherited
kepyur decoder lineage and the GPL-2.0 Play RX adaptation history. **GO** for that DSP change under
GPL-2.0-only, preserving existing attribution and adding the normal modified-file/date notice
required by GPLv2 §2(a) when modifying inherited files.

### 3. Pinned dependencies

| Component | Exact pin | License evidence |
|---|---|---|
| `third_party/wifi-sdr` | `6b70d2275b29afbd179b0bceaecba2c1c16db2b4` | Its README says `src/` and `tools/` are GPL-2.0-only; its report says GPL-2.0. |
| Nested `external/devourer` | `f46c28a7d254edbb08a32cf63073c0cde2224964` | `snokvist/devourer` is GPL-2.0. |
| `third_party/libusb` | `15a7ebb4d426c5ce196684347d2b7cafad862626` | Upstream `COPYING` is LGPL version 2.1; the submodule retains its license text. |

### 4. Bundled assets and notices

- `android/app/src/main/assets/osd/BTFL_000.bmp` is the unmodified HDZero OSD font under MIT.
  Its copyright and full MIT notice are retained below.
- `web/site/coi-serviceworker.js` is under MIT. Its adjacent
  `web/site/coi-serviceworker.LICENSE` already contains the full license; the top-level notices
  now also identify it and reproduce the notice.
- IBM Plex font files are not present in the current fork tree, so no IBM Plex notice is needed.
- wifi-sdr's README says vendor firmware/driver material is extracted locally and not committed;
  no such vendor payload is included in the audited repository tree.

## Implementation

- Added the canonical GNU GPL version 2 license text as root `LICENSE`.
- Made the README's project license declaration explicit as SPDX `GPL-2.0-only`.
- Expanded `THIRD_PARTY_NOTICES.md` to identify GPL-derived code, pinned submodules, LGPL-2.1
  libusb, the existing HDZero MIT font, and the previously unlisted coi-serviceworker MIT asset.
- No application source or submodule contents were changed.

## Tests

- Compared fork lineage and commit graph against the exact upstream refs listed above.
- Checked the relevant file histories and import commits for the planned DSP source.
- Checked the current recursive tree for submodule pins and bundled assets.
- Documentation-only change; no application build or runtime tests were run.

## Recommendation

**GO** for new work in `native/dsp/video.cpp` under `GPL-2.0-only`. Keep all third-party
components under their own stated licenses and update this file/notices whenever submodule pins or
bundled assets change. This is a source/provenance audit, not a legal opinion.
