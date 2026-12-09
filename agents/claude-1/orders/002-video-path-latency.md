# TASK HW-002 — Analog video DSP pipeline and latency baseline

STATUS: READY

## Objective
Map and measure the existing analog video pipeline before proposing optimizations.

## Scope
- Trace USB IQ/sample input through FM demodulation, sync detection, PAL/NTSC decoding, filtering and rendering.
- Identify thread boundaries, queues, buffering, copies and frame/line presentation path.
- Inspect existing native tests and replay tools.
- Define a reproducible glass-to-screen latency measurement and report uncertainty.
- Identify low-risk opportunities for lower latency and lower CPU use.

## Deliverable
`agents/claude-1/results/002-video-path-latency.md`: pipeline diagram, source paths, measured/known latency evidence, benchmark protocol and prioritized opportunities.

## Constraints
Do not claim performance improvements without a measured before/after result. No code changes in this audit.
