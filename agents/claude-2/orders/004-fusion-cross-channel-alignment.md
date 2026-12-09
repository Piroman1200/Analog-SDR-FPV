# TASK FUS-002 — Cross-channel line registration and drift study

STATUS: READY

## Objective
Specify how independently decoded receiver streams can be registered in time and raster position before pixel-region selection.

## Scope
- Analyze the effects of independent RF tuning offsets, receiver sample clocks, decoder line PLLs, line start phase, PAL/NTSC timing, field parity and USB scheduling jitter.
- Distinguish each decoder's own flywheel synchronization from the separate cross-channel registration required by fusion.
- Propose a low-latency streaming alignment method using line timestamps/sequence metadata and bounded line/region queues.
- Define how to estimate and track horizontal active-video offset, line identity, vertical/field correspondence and slow clock drift.
- Define confidence gates, maximum correction slew, stale-line handling, holdover, reacquisition and fallback when one channel loses sync.
- Estimate memory/latency cost for 2- and 4-receiver operation.

## Explicit requirements
- Per-channel flywheel sync remains fully independent.
- Cross-channel alignment must not feed corrections back into another channel's decoder PLL.
- Avoid full-frame buffering. State a bounded buffering budget and explain its latency.
- Treat line/field correspondence and sub-line horizontal registration as separate problems.

## Constraints
- Research/design only; do not modify application source.
- Do not assume hardware sample-clock coherence or phase-coherent IQ combining.
- Ground all claims in source inspection, equations or primary references. Label assumptions and unknowns.

## Deliverable
`agents/claude-2/results/004-fusion-cross-channel-alignment.md`

## Acceptance criteria
A proposed alignment state machine, timestamp/sequence model, drift estimator, queue/buffer budget, failure handling and measurable pass/fail criteria for a two-receiver experiment.
