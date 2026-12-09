# TASK UP-002 — Multi-receiver diversity and fusion feasibility

STATUS: READY

## Objective
Determine which multi-receiver strategies are technically credible with independent USB RTL8812BU adapters.

## Scope
- Compare receiver selection, packet/sample diversity, decoded-video selection, line/strip fusion and pixel-level fusion.
- Analyze independent RF oscillators, sample clocks, tuning offsets, gain calibration, USB buffering and drift.
- Quantify USB bandwidth, CPU and memory scaling for 2 and 4 adapters.
- Define a minimum two-receiver experiment with measurable pass/fail criteria and safe fallback to one receiver.

## Constraints
Do not assume phase-coherent IQ combining. Distinguish RF/IQ-domain combining from decoded-video-domain fusion. Research/design only; do not implement.

## Deliverable
`agents/claude-2/results/002-multi-receiver-study.md` with trade-off table, architecture recommendation, risks and experiment plan.
