# Upstream provenance and licensing register

This register transfers the provenance findings from the former SDR-FPV planning repository. It is intentionally conservative: a fork relationship, README credit or dependency name does not by itself establish the exact license and revision of every file.

## Primary codebase

### Auburn/fpvDROID
- Repository: https://github.com/Auburn/fpvDROID
- Forked here as: https://github.com/Piroman1200/Analog-SDR-FPV
- Fork point: `main` at `565a8b6ad10153a449c812ff7667cf59475958c5` (2026-12-09)
- Relationship: Android analog/HDZero receiver based on kepyur.
- Current use: this repository is a GitHub fork; the complete source tree and upstream Git history are present.
- Important: repository metadata at the time of review did not identify a root license. Verify the legal licensing basis for the fpvDROID application and each inherited component before redistributing modified binaries or code. Do not infer a blanket license solely from the GitHub fork relationship.

### gilankpam/kepyur
- Repository: https://github.com/gilankpam/kepyur
- Relationship: upstream project from which fpvDROID is forked.
- Inspected license in the former planning work: GNU GPL version 2 without an “or later” option (GPL-2.0-only).
- Exact inspected LICENSE blob SHA: `1f963da0d1ca40ea60730c03befcbbc6771740c3`.
- Required follow-up: establish which files in current fpvDROID are inherited from kepyur and confirm notices and corresponding source obligations.

## Components identified in fpvDROID

| Component | Repository | Reported role | Required verification |
|---|---|---|---|
| Play RX | https://github.com/scerstt/PlayRX | Picture processing, antenna diversity, tuning beside channel, USB stream robustness | Exact commit, license and copied/adapted paths |
| wifi-sdr | https://github.com/gilankpam/wifi-sdr (upstream https://github.com/snokvist/wifi-sdr) | RTL8812BU raw sample acquisition; branch `kepyur-base` | Exact submodule gitlink SHA, license text and modifications |
| devourer | https://github.com/OpenIPC/devourer | Adapter raw-sample support | Exact dependency revision, license and distribution obligations |
| FPVDesktopWiFiReceiver | https://github.com/Pwn3dP4nd4/FPVDesktopWiFiReceiver | Digital signal detection / Wi-Fi channel analysis concepts referenced in current fpvDROID docs | Identify exact copied code, if any; verify license and attribution |
| HDZero goggles | https://github.com/hd-zero/hdzero-goggle | OSD font asset | Existing upstream notice identifies `android/app/src/main/assets/osd/BTFL_000.bmp` as unmodified and includes the MIT notice; preserve it |

## Current repository files to inspect
- `THIRD_PARTY_NOTICES.md`
- `.gitmodules`
- `third_party/wifi-sdr` (submodule; inspect its gitlink commit)
- `third_party/libusb` (submodule; inspect its gitlink commit)
- `patches/` (patches may adapt external projects; inspect patch headers and corresponding upstream revisions)
- `docs/development.md`

## Rules for future reuse
For each third-party component, record canonical URL, author/maintainer, exact immutable commit or release, license identifier and license text location, paths used, modifications, and required notices. Preserve copyright headers and upstream license files. Distinguish original work, verbatim reuse, adaptations and research influence. If license or provenance is unclear, stop code reuse and report BLOCKED rather than guessing.

Do not replace the repository's existing `THIRD_PARTY_NOTICES.md`; extend it with verified findings and keep the original HDZero MIT notice intact.
