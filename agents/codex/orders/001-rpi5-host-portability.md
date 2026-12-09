# Task: Raspberry Pi 5 host-portability feasibility

## Objective
Determine the minimum engineering work required to run the analog receiver/fusion pipeline on Raspberry Pi 5 (2 GB target) as a low-latency standalone host, without compromising the existing Android application.

## Scope
- Map Android-specific dependencies across native DSP, radio acquisition, JNI and rendering.
- Identify reusable portable C/C++ modules and Android-only boundaries.
- Compare viable Linux capture/display paths for RTL8812BU adapters and decoded video output.
- Estimate CPU, RAM, USB bandwidth and thermal headroom for 1/2/4 receivers; clearly label estimates and unknowns.
- Propose a thin host abstraction and staged proof-of-concept milestones; avoid broad rewrites.
- Define latency instrumentation and measurable acceptance criteria for first video and 2-receiver operation.

## Deliverable
`agents/codex/results/001-rpi5-host-portability.md` with dependency map, source references, build/toolchain requirements, resource budget, risks and a GO / CONDITIONAL / NO-GO recommendation.

## Constraints
- Research/design only; no application-source changes and no code copying.
- Do not repeat the generic adapter feasibility audit or decoder latency audit.
- Use primary source/build evidence; do not claim a module is portable until verified.
- Keep Android as a supported baseline and preserve its single-receiver path.

## Handoff
Fresh clone from `main`; branch `agent/HOST-001-rpi5-portability`; submit a focused PR. Do not merge.