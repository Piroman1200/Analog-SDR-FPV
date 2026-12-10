# ChatGPT Reviewer — active work queue

**Owner:** ChatGPT Reviewer  
**Repository:** `Piroman1200/Analog-SDR-FPV`  
**Policy:** Reviewer owns independent evidence gathering, risk audits, test strategy and critical review. Reviewer does not silently merge or modify application source while performing an audit.

## Assigned issues

| Issue | Task | Responsibility | Exit criteria |
|---|---|---|---|
| [#2](https://github.com/Piroman1200/Analog-SDR-FPV/issues/2) | HW-001 — adapter/USB feasibility | Verify candidate adapter revisions, chipset/VID:PID, driver and OS support, acquisition path and RF chain. | Primary-source evidence; separate verified facts, assumptions and unknowns; no purchasing recommendation without exact revision evidence. |
| [#4](https://github.com/Piroman1200/Analog-SDR-FPV/issues/4) | UP-001 — upstream/dependency provenance | Maintain upstream commit/path/license map and verify dependency/submodule/patch/asset notices. | Build on completed LIC-001 audit; do not reopen resolved GPL blocker without new evidence; identify any remaining gaps. |
| [#5](https://github.com/Piroman1200/Analog-SDR-FPV/issues/5) | REV-001 — baseline review | Independently inspect inherited source, documentation, submodule pins, PR scope and task acceptance criteria. | Findings with severity and exact paths/commits; confirm no unsupported claims or unintended inherited-source changes. |
| [#7](https://github.com/Piroman1200/Analog-SDR-FPV/issues/7) | TEST-001 — replay/regression strategy | Define deterministic native/replay tests, build matrix, CI split and latency instrumentation. | Reproducible commands, dataset/fixture format, PAL/NTSC/dropout/restart cases and hardware-only test boundary. |
| [#16](https://github.com/Piroman1200/Analog-SDR-FPV/issues/16) | FUS-003 — pixel-region selector | Independently assess region selection, quality features, hysteresis, fallback and PAL/NTSC colour-boundary correctness against actual decoder format. | Design-only report; depends on #14 and #15 contracts; no source changes before review. |
| [#21](https://github.com/Piroman1200/Analog-SDR-FPV/issues/21) | HOST-001 — Raspberry Pi 5 portability (Phase 2, deferred) | After Phase 1 succeeds, audit Android/native boundaries, Linux USB/display options, build toolchain and Raspberry Pi 5 resource budget. | Explicitly deferred. Do not spend Phase 1 effort on Raspberry Pi or 1/2/4-adapter scaling; Android single-dongle/two-channel fusion is the current acceptance target. |

| [#37](https://github.com/Piroman1200/Analog-SDR-FPV/issues/37) | HW-001 — verify single-dongle dual-source interface | Independently verify the exact two receiver modules, RF/tuner or video-capture topology, exposed signals, USB concurrency, timestamps, bandwidth and latency. | Evidence-backed interface note and GO/NO-GO; do not assume one RTL8812BU provides two independent receiver paths; no multi-dongle or Raspberry Pi detour. |

## Review protocol

- Review orchestrator outputs for evidence, scope, correctness, latency/memory consequences and regression risk.
- Distinguish source-verified facts from hypotheses and proposed designs.
- Check every proposed cross-channel feature against independent decoder clocks and per-channel sync isolation.
- Require byte-identical single-receiver bypass tests and PAL/NTSC colour-boundary fixtures before accepting fusion implementation.
- Review PRs; do not merge on behalf of the repository owner.
- Independently review orchestrator implementation PRs for #39, #43 and #45 against sanitizer, timestamp and comb-row acceptance criteria.
- Treat #20 multi-adapter runtime and #21 Raspberry Pi portability as deferred Phase 2 work; neither may block the first Android single-dongle/two-channel prototype.
- Treat #20 multi-adapter runtime and #21 Raspberry Pi portability as deferred Phase 2 work; neither may block the first Android single-dongle/two-channel prototype.
- No external agent is assumed to be running. Do not retain obsolete assignments to unavailable agents.
