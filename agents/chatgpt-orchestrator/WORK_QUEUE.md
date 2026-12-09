# ChatGPT Orchestrator — active work queue

**Owner:** ChatGPT Orchestrator  
**Repository:** `Piroman1200/Analog-SDR-FPV`  
**Policy:** Orchestrator owns architecture, integration, dependency sequencing and technical work that crosses subsystem boundaries. Reviewer independently audits the outputs. No external agent is assumed to be running.

## Assigned issues

| Issue | Task | Responsibility | Dependencies / exit criteria |
|---|---|---|---|
| [#3](https://github.com/Piroman1200/Analog-SDR-FPV/issues/3) | HW-002 — DSP path and latency baseline | Trace IQ→FM→sync→PAL/NTSC→render, queue/copy boundaries, measurement protocol and uncertainty. | Source-backed pipeline map; reproducible latency method; no performance claims without measurements. |
| [#6](https://github.com/Piroman1200/Analog-SDR-FPV/issues/6) | UP-002 — multi-receiver feasibility | Compare receiver selection, IQ diversity and decoded-video fusion; quantify clock independence, USB/CPU/memory risks and minimum two-receiver experiment. | Separate facts from estimates; no coherent-IQ assumption; measurable two-receiver pass/fail criteria. |
| [#8](https://github.com/Piroman1200/Analog-SDR-FPV/issues/8) | ORCH-001 — integration roadmap | Maintain module map, staged roadmap, issue dependencies and integration decisions. | Incorporate reviewer reports; keep roadmap aligned with current main and PR status. |
| [#14](https://github.com/Piroman1200/Analog-SDR-FPV/issues/14) | FUS-001 — decoder line interface | Verify existing per-decoder sync/field state and identify safe final-line callback, metadata and buffer lifetime. | Read-only audit first; no second flywheel implementation; preserve exact single-receiver path. |
| [#15](https://github.com/Piroman1200/Analog-SDR-FPV/issues/15) | FUS-002 — cross-channel registration | Design line/field correspondence, active-video offset, drift tracking, uncertainty and bounded holdover. | Blocked until #14 contract is reviewed; downstream only, never feed corrections into decoder PLLs. |
| [#20](https://github.com/Piroman1200/Analog-SDR-FPV/issues/20) | RT-001 — multi-adapter runtime | Design per-device lifecycle, USB selection, bounded queues, restart/failure isolation and safe fallback. | Preserve one-adapter behaviour; coordinate with #6 and host constraints in #21. |

## Execution order

1. Complete/review #3, #6 and #14 source-backed audits.
2. Resolve interface and acquisition constraints with reviewer findings from #2, #4, #7 and #21.
3. Finalize #15 only against the verified #14 line contract.
4. Integrate #20 runtime with independent receiver instances and bounded queues.
5. Update #8 roadmap; authorize implementation only after the design gates pass.

## Engineering constraints

- Each physical receiver owns independent decoder horizontal flywheel/PLL and vertical/field tracking. Verify existing implementation before proposing new sync algorithms.
- Cross-channel registration is downstream and does not control decoder sync loops.
- Do not equate independent local line counters or assume shared sample clocks.
- Fusion selects complete decoded pixels in small horizontal regions; no blending of unrelated streams.
- No full-frame buffering; one-receiver mode remains the byte-identical/latency reference.
- Preserve upstream notices and the audited GPL-2.0-only basis; re-audit new dependencies and assets.
- Never claim task execution, tests, hardware measurements or agent availability without evidence.
