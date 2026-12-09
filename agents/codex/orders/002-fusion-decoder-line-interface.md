# Codex task FUS-001 — Per-channel decoder synchronization and line interface audit

STATUS: READY

## Objective
Determine the smallest safe extension point for pixel-region fusion after the existing decoder, while preserving independent synchronization for every physical receiver.

## Scope
- Trace the decoder path from radio/front end through decoder, line/field processing and frame sink.
- Identify the exact line-completion point and whether decoded pixels are available before strip/frame assembly.
- Inventory per-receiver state: horizontal flywheel/PLL, vertical/field tracking, holdover, sync confidence, colour/chroma state and line timing.
- Propose an additive per-line callback/data contract: buffer lifetime, pixel format, width, active-video bounds, per-channel sequence, field/parity, line identity, timing and sync metadata.
- Preserve the existing single-receiver output path.
- Identify threading, callback, queue and buffer-lifetime hazards.

## Explicit requirements
- Independent decoder and flywheel per physical receiver; no shared sync loop or mutable decoder state.
- One receiver's dropout/reacquisition must not perturb another receiver.
- Do not assume independent line counters are cross-channel aligned.
- Streaming interface; no full-frame buffering.

## Constraints
- Read-only audit/design. No application-source changes.
- Cite exact paths, symbols, line ranges and baseline commit.
- Separate current behaviour from proposed changes.
- Do not invent timing precision or confidence values.

## Deliverable
agents/codex/results/002-fusion-decoder-line-interface.md

## Acceptance
Source-grounded call graph, line handoff identification, C++ interface sketch, per-channel state inventory, compatibility risks and implementation steps.

## Handoff
Work from fresh main; branch agent/FUS-001-decoder-line-interface; submit focused PR; do not merge.
