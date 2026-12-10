# ChatGPT Orchestrator — active work queue

**Owner:** ChatGPT Orchestrator  
**Repository:** `Piroman1200/Analog-SDR-FPV`  
**Policy:** Orchestrator owns architecture, integration, dependency sequencing and technical work that crosses subsystem boundaries. Reviewer independently audits the outputs. No external agent is assumed to be running.

## Assigned issues

| Issue | Task | Responsibility | Dependencies / exit criteria |
|---|---|---|---|
| [#3](https://github.com/Piroman1200/Analog-SDR-FPV/issues/3) | HW-002 — DSP path and latency baseline | Trace IQ→FM→sync→PAL/NTSC→render, queue/copy boundaries, measurement protocol and uncertainty. | Source-backed pipeline map; reproducible latency method; no performance claims without measurements. |
| [#6](https://github.com/Piroman1200/Analog-SDR-FPV/issues/6) | UP-002 — single-dongle, dual-receiver feasibility | Verify how one host-facing USB device supplies two independent analog video sources; map RF/tuner/bridge/capture topology, formats, clocks, decoder isolation and minimum two-channel experiment. | Android is the Phase 1 host; Raspberry Pi and multiple dongles are out of scope. Do not assume one RTL8812BU exposes two independent receivers. Establish evidence-backed pass/fail criteria and single-source fallback. |
| [#8](https://github.com/Piroman1200/Analog-SDR-FPV/issues/8) | ORCH-001 — integration roadmap | Maintain module map, staged roadmap, issue dependencies and integration decisions. | Incorporate reviewer reports; keep roadmap aligned with current main and PR status. |
| [#14](https://github.com/Piroman1200/Analog-SDR-FPV/issues/14) | FUS-001 — decoder line interface | Verify existing per-decoder sync/field state and identify safe final-line callback, metadata and buffer lifetime. | Read-only audit first; no second flywheel implementation; preserve exact single-receiver path. |
| [#15](https://github.com/Piroman1200/Analog-SDR-FPV/issues/15) | FUS-002 — cross-channel registration | Design line/field correspondence, active-video offset, drift tracking, uncertainty and bounded holdover. | Blocked until #14 contract is reviewed; downstream only, never feed corrections into decoder PLLs. |
| [#20](https://github.com/Piroman1200/Analog-SDR-FPV/issues/20) | RT-001 — multi-adapter runtime (Phase 2, deferred) | Retain the follow-up design for 2–4 independent USB adapters, device lifecycle, hotplug/restart, bounded queues and failure isolation. | Not a Phase 1 task. Do not implement or spend active effort until Android single-dongle/two-channel fusion is demonstrated. |

| [#39](https://github.com/Piroman1200/Analog-SDR-FPV/issues/39) | BUG — non-wrapping Fold bounds | Fix the ASan-confirmed prefix-sum out-of-bounds read, add a deterministic edge-window regression, and preserve pulse detection behavior. | Reproduce and validate under ASan/UBSan; run weak-signal and full hardware-free Release tests. Adjust unrelated sanitizer timeouts separately. |
| [#43](https://github.com/Piroman1200/Analog-SDR-FPV/issues/43) | FUS-004 — tracked line-origin timestamp helper | Implement the pure arithmetic helper and deterministic tests; keep it separate from decoder state and callback work. | Reject invalid inputs; preserve single-receiver behavior; run focused and Release tests; independent review before merge. |
| [#45](https://github.com/Piroman1200/Analog-SDR-FPV/issues/45) | FUS-005 — optional completed-line callback | Implement additive `LineSink` with notch/comb-safe delayed-row metadata, borrowed-buffer lifetime and disabled-by-default behavior. | Gated on acceptance of FUS-001 contract; preserve FrameSink/LineTimes output; pass PAL/NTSC, rollover, stale-epoch and independent-decoder tests. |

## Execution order

1. Complete/review #3, #6 and #14 source-backed audits for the Android, one-USB-device/two-logical-channel target.
2. Resolve interface and acquisition constraints with reviewer findings from #2, #4 and #7; #21 remains deferred Phase 2 and is not a Phase 1 dependency.
3. Finalize #15 only against the independently accepted #14 line contract.
4. Implement and measure two-channel fusion on Android through one host-facing USB device, preserving the single-channel fallback.
5. Keep #20 multi-adapter runtime and #21 Raspberry Pi portability deferred until the Phase 1 prototype passes measured acceptance gates.
6. Update #8 roadmap; authorize implementation only after the design gates pass.

## Engineering constraints

- Each physical receiver owns independent decoder horizontal flywheel/PLL and vertical/field tracking. Verify existing implementation before proposing new sync algorithms.
- Cross-channel registration is downstream and does not control decoder sync loops.
- Do not equate independent local line counters or assume shared sample clocks.
- Fusion selects complete decoded pixels in small horizontal regions; no blending of unrelated streams.
- No full-frame buffering; one-receiver mode remains the byte-identical/latency reference.
- Preserve upstream notices and the audited GPL-2.0-only basis; re-audit new dependencies and assets.
- Never claim task execution, tests, hardware measurements or agent availability without evidence.
