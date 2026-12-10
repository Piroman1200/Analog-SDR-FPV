# ChatGPT Orchestrator — active work queue

**Owner:** ChatGPT Orchestrator  
**Repository:** `Piroman1200/Analog-SDR-FPV`  
**Policy:** Orchestrator owns architecture, integration, dependency sequencing and technical work that crosses subsystem boundaries. Reviewer independently audits the outputs. No external agent is assumed to be running.

## Assigned issues

| Issue | Task | Responsibility | Current status / exit criteria |
|---|---|---|---|
| [#3](https://github.com/Piroman1200/Analog-SDR-FPV/issues/3) | HW-002 — DSP path and latency baseline | Trace IQ→FM→sync→PAL/NTSC→render, queue/copy boundaries and measurement protocol. | **PARTIAL:** report merged in PR #27; controlled current-hardware optical/internal baseline still required. |
| [#6](https://github.com/Piroman1200/Analog-SDR-FPV/issues/6) | UP-002 — single-dongle, dual-receiver feasibility | Verify how one host-facing USB device supplies two independent analog video sources; map RF/tuner/bridge/capture topology, formats, clocks, decoder isolation and minimum two-channel experiment. | **PARTIAL / hardware blocked:** broad study merged in PR #28; bridge qualification remains draft PR #54. Android is Phase 1; Raspberry Pi and multiple dongles are out of scope. |
| [#8](https://github.com/Piroman1200/Analog-SDR-FPV/issues/8) | ORCH-001 — integration roadmap | Maintain module map, staged roadmap, issue dependencies and integration decisions. | **ACTIVE:** this status refresh updates the roadmap and queue against current main/PR state. |
| [#14](https://github.com/Piroman1200/Analog-SDR-FPV/issues/14) | FUS-001 — decoder line interface | Verify existing per-decoder sync/field state and identify safe final-line callback, metadata and buffer lifetime. | **COMPLETE (design/audit):** PR #24 merged; implementation/validation tracked in #45 / PR #49. |
| [#15](https://github.com/Piroman1200/Analog-SDR-FPV/issues/15) | FUS-002 — cross-channel registration | Design line/field correspondence, active-video offset, drift tracking, uncertainty and bounded holdover. | **COMPLETE (design):** PR #25 merged; replay and Android hardware validation remain follow-up gates. |
| [#20](https://github.com/Piroman1200/Analog-SDR-FPV/issues/20) | RT-001 — multi-adapter runtime (Phase 2, deferred) | Retain the follow-up design for 2–4 independent USB adapters, device lifecycle, hotplug/restart, bounded queues and failure isolation. | **DEFERRED:** PR #26 design merged; do not implement until the Android single-device/two-source Phase 1 prototype passes. |
| [#43](https://github.com/Piroman1200/Analog-SDR-FPV/issues/43) | FUS-004 — tracked line-origin timestamp helper | Implement pure arithmetic helper and deterministic tests. | **IN PR:** implementation is included in draft PR #49; keep open until PR validation/review completes. |
| [#45](https://github.com/Piroman1200/Analog-SDR-FPV/issues/45) | FUS-005 — optional completed-line callback | Implement additive LineSink with notch/comb-safe delayed-row metadata and borrowed-buffer lifetime. | **IN PR:** draft PR #49; Release CTest passed on recorded head, ASan/UBSan and independent review remain gates. |

## Other active repository gates

- **UP-001 (#4 / PR #29):** partial provenance audit; active Kestrel header include closure and per-header notice classification remain incomplete. Keep the report explicitly PARTIAL/BLOCKED.
- **Dual-CVBS bridge qualification (PR #54):** no candidate is accepted until independent simultaneous streams are verified from descriptors and tested on the target Android host.
- **FUS-003 (#16):** reviewer-owned design; no selector implementation until the accepted line and registration contracts are available and reviewed.
- **BUG #39:** closed after the Fold bounds fix; retain the regression tests.
- **LIC-001:** completed by merged PR #22; preserve GPL-2.0-only project licensing and all third-party notices.

## Execution order

1. Keep #3 and #6 open until their physical measurement/bridge-validation gates are met; do not substitute documentation for hardware evidence.
2. Finish independent review and exact-head Release + ASan/UBSan validation of PR #49 before accepting the timestamp helper/completed-line callback.
3. Keep PR #54 draft until simultaneous two-stream UVC capability is proven on Android.
4. Reconcile reviewer-owned FUS-003 only against accepted FUS-001/FUS-002 contracts; do not build a selector/scheduler prematurely.
5. Keep #20 multi-adapter runtime and Raspberry Pi portability deferred until the single-device/two-source Phase 1 prototype passes.
6. Update the integration roadmap whenever a PR merges, closes without merge, or changes the hardware/validation gate.

## Engineering constraints

- Each physical receiver owns independent decoder horizontal flywheel/PLL and vertical/field tracking. Verify existing implementation before proposing new sync algorithms.
- Cross-channel registration is downstream and does not control decoder sync loops.
- Do not equate independent local line counters or assume shared sample clocks.
- Fusion selects complete decoded pixels in small horizontal regions; no blending of unrelated streams.
- No full-frame buffering; one-receiver mode remains the byte-identical/latency reference.
- Preserve upstream notices and the audited GPL-2.0-only basis; re-audit new dependencies and assets.
- Never claim task execution, tests, hardware measurements or agent availability without evidence.
