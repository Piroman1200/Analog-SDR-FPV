# TASK UP-001 — Upstream implementation and license audit

STATUS: READY

## Objective
Map reusable upstream technical work and legal obligations without copying additional code.

## Scope
Audit:
- https://github.com/Auburn/fpvDROID (this repository's parent)
- https://github.com/gilankpam/kepyur
- https://github.com/scerstt/PlayRX
- https://github.com/gilankpam/wifi-sdr and https://github.com/snokvist/wifi-sdr
- https://github.com/OpenIPC/devourer
- https://github.com/Pwn3dP4nd4/FPVDesktopWiFiReceiver
- https://github.com/hd-zero/hdzero-goggle
- https://github.com/libusb/libusb

For each, record exact relevant commit, license, paths, dependency role, modifications and reuse status. Inspect submodule gitlinks, patches and existing third-party notices. If license is unclear, mark reuse BLOCKED.

## Constraints
- Research only; do not copy code or change application source.
- Do not infer license from repository lineage or README statements.
- Separate proven functionality from assumptions.

## Deliverables
- `agents/claude-2/results/001-upstream-audit.md`
- Update `docs/upstream-provenance.md` and `THIRD_PARTY_NOTICES.md` only with verified facts.
