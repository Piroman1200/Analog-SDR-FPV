# Task: Multi-adapter runtime and stream supervision

## Objective
Design the runtime that owns 2–4 independent RTL8812BU receivers and feeds their decoded video into the fusion pipeline without coupling their acquisition or sync state.

## Scope
- Trace the current adapter discovery, USB open/claim, radio start/stop, sample delivery and recovery paths.
- Specify per-device identity, lifecycle state machine, hotplug/restart handling and failure isolation.
- Define bounded per-device IQ queues and decoded-line queues, backpressure/drop policy and ownership/threading.
- Explain how channel tuning and gain changes are coordinated without assuming shared RF/sample clocks.
- Identify Android USB Host API constraints and Linux/Raspberry Pi deployment differences from source evidence.
- Define safe single-receiver fallback when any secondary device fails.

## Deliverable
`agents/claude-4/results/001-multi-adapter-runtime.md` with source paths/symbols, state diagrams, queue sizing rationale, resource estimates for 2/4 adapters, risks and implementation milestones.

## Constraints
- Research/design only; no application-source changes.
- Do not duplicate the RF hardware audit or cross-channel pixel alignment tasks.
- Do not assume multiple adapters can sustain advertised sample rates simultaneously; identify measurements needed.
- Preserve existing one-adapter behavior.
- Cite exact baseline commit and distinguish verified facts from proposals.

## Handoff
Fresh clone from `main`; branch `agent/RT-001-multi-adapter-runtime`; submit a focused PR. Do not merge.