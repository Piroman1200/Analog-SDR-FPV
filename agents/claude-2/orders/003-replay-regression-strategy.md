# TASK TEST-001 — Build, replay and regression test strategy

STATUS: READY

## Objective
Define a reproducible build and validation pipeline for the existing fpvDROID codebase, including deterministic testing that does not require live RF hardware.

## Scope
- Audit Android/native build scripts, CMake targets, native test utilities and existing recorded-IQ/video replay tools.
- Propose a platform-neutral recorded-IQ/video replay harness where practical.
- Define deterministic tests for sync lock, PAL/NTSC detection, dropped samples, stream restart, frame continuity and latency instrumentation.
- Identify CI jobs that can run without physical RF hardware and tests that require hardware.
- Document exact build/test commands and environment prerequisites.

## Constraints
- Do not claim hardware compatibility or test success without evidence.
- Do not add large test dependencies without justification.
- Research/design first; implementation requires a separate scoped task/PR.

## Deliverable
`agents/claude-2/results/003-replay-regression-strategy.md` with dependency map, commands, proposed CI matrix, regression dataset format, acceptance criteria and known limitations.
