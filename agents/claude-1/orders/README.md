# Claude 1 orders

Assignments here are optional research requests. The Orchestrator and Reviewer must proceed without their completion.

## C1-001 — Receiver hardware and synchronization feasibility

**Status:** AVAILABLE / OPTIONAL

Investigate the practical hardware and software constraints for the planned multi-receiver analog FPV SDR system, with emphasis on RTL8812BU-class USB receivers.

Answer:
1. What raw sample/data paths are actually exposed by the relevant chipset/driver stacks?
2. What are the realistic USB bandwidth and host-processing limits for 1, 2 and 4 receivers?
3. What synchronization primitives are available, and what must be estimated in software independently per receiver?
4. What are the risks of flywheel/clock tracking and pixel-level fusion when receivers are not phase- or sample-clock-locked?
5. Which assumptions need bench measurements before implementation?

Deliver a concise research report with source links, exact revisions where applicable, confidence levels, risks and recommended measurements. Research only; no code is required. This report is advisory and must not be a prerequisite for implementation.
