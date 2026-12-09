# Codex task RT-001 — Multi-adapter runtime and independent stream supervision

STATUS: READY

## Objective
Design the runtime that owns 2–4 independent RTL8812BU receivers and feeds decoded video into fusion without coupling acquisition or sync state.

## Scope
- Trace adapter discovery, USB open/claim, radio start/stop, sample delivery and recovery.
- Specify per-device identity, lifecycle state machine, hotplug/restart handling and failure isolation.
- Define bounded per-device IQ and decoded-line queues, backpressure/drop policy and ownership/threading.
- Explain tuning/gain coordination without assuming shared RF/sample clocks.
- Identify Android USB Host API constraints and Linux/Raspberry Pi deployment differences.
- Define safe single-receiver fallback when a secondary device fails.

## Constraints
- Research/design only; no application-source changes.
- Do not duplicate RF hardware feasibility, cross-channel alignment or the decoder-interface audit.
- Do not assume advertised sample rates are sustainable simultaneously.
- Preserve one-adapter behaviour.
- Cite exact source paths/symbols and baseline commit; distinguish facts from proposals.

## Deliverable
agents/codex/results/003-multi-adapter-runtime.md

## Acceptance
Source-backed lifecycle/state diagrams, queue sizing rationale, 2/4-adapter resource estimates, failure policy, risks and implementation milestones.

## Handoff
Fresh clone from main; branch agent/RT-001-multi-adapter-runtime; focused PR; do not merge.
