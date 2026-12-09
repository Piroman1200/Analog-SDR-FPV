# TASK FUS-001 — Per-channel decoder synchronization and line interface audit

STATUS: READY

## Objective
Determine the smallest safe extension point for pixel-region fusion after the existing fpvDROID decoder, while preserving independent synchronization for every physical receiver.

## Scope
- Trace the complete analog decoder path from each `Radio` / `FrontEnd` through `Decoder`, line drawing, field rhythm, deinterlacing and `FrameSink`.
- Identify the exact line-completion point and whether decoded pixels are available before strip/frame assembly.
- Document all state that must remain private to one receiver: horizontal flywheel/PLL, vertical/field tracking, holdover/coast, sync confidence, colour burst/chroma state and line timing.
- Propose an additive per-line callback/data contract for fusion. Include buffer lifetime, pixel format, width, active-video bounds, per-channel sequence, field/parity, line identity, timing and sync-quality metadata.
- Explain how to keep the current single-receiver FrameSink path behaviourally unchanged.
- Identify thread ownership, callback context, queueing and lifetime hazards.

## Explicit requirements
- Each physical receiver must own an independent decoder and flywheel. No shared sync loop or shared mutable decoder state.
- A sync dropout or reacquisition on one channel must not change another channel's PLL, field state or output.
- Do not assume that independent decoder line counters are already cross-channel aligned.
- Keep the interface streaming; do not require full-frame buffering.

## Constraints
- Audit/design only. Do not modify application source.
- Cite exact source paths, symbols and line ranges at the inspected baseline commit.
- Separate current behaviour from proposed changes.
- Do not invent timing precision or confidence values not currently exposed.

## Deliverable
`agents/claude-1/results/003-fusion-decoder-line-interface.md`

## Acceptance criteria
A source-grounded call graph, identification of the line handoff point, a proposed C++ interface sketch, per-channel state inventory, compatibility risks and concrete follow-on implementation steps.
