# TASK QWEN-001 — Independent review of completed-line sink and timing

STATUS: READY

## Objective

Independently review the current completed-decoded-line sink implementation and determine whether it is a safe foundation for cross-channel line alignment and pixel-region fusion.

Primary candidate: PR #49 (newer completed-line sink implementation).
Competing/older implementation: PR #46.
Timestamp arithmetic dependency: PR #44.

## Scope

1. Read `AGENTS.md`, the exact current PR #49 diff and tests, then inspect the relevant decoder, line-separator, comb-filter, timestamp and CI workflow code.
2. Compare #49 with #46. Identify which implementation should be retained; do not assume the newer PR is correct merely because it is newer.
3. Trace metadata lifecycle: source block/raw-IQ timestamp -> discriminator sample domain -> tracked line coordinate -> delayed comb candidate -> completed row -> callback.
4. Verify that #49 uses the integer-distance/fractional-remainder arithmetic from #44 rather than converting absolute sample counters to `double`. Inspect the >2^53 regression and identify any missing end-to-end decoder test.
5. Check generation/epoch invalidation, PAL/NTSC field handling, final-row drain, missing-sample coverage, timestamp units and callback/no-callback equivalence.
6. Audit CI workflow target names against actual CMake target/executable names and inspect workflow results for the exact current head SHA.
7. Identify races, lifetime hazards, stale metadata, off-by-one errors, undefined behaviour and assumptions that fail when two independent decoders run concurrently.
8. Determine whether the interface exposes sufficient metadata for later cross-channel alignment without implying shared clocks, shared line counters or phase-coherent IQ.

## Constraints

- Review only. Do not push commits, edit PR branches or approve your own work.
- Do not claim native CI, sanitizer, Android or hardware tests passed unless you personally verify the evidence.
- Do not broaden scope into a rewrite or implement FUS-002/FUS-003.
- Preserve existing single-receiver behaviour as the baseline.
- Respect GPL-2.0-only and all upstream attribution requirements. Do not copy third-party code.

## Deliverable

Create `agents/qwen-reviewer/results/001-fus-005-review.md` in a dedicated branch named `agent/QWEN-001-fus-005-review`, then open a focused PR. Use the handoff format in `AGENTS.md`.

## Required report structure

- TASK ID
- STATUS: COMPLETE / PARTIAL / BLOCKED
- REVIEWED COMMIT SHA
- FINDINGS, ordered by severity (include file and line references)
- COMPARISON: #46 versus #49 and recommended retained implementation
- METADATA / TIMING TRACE
- TESTS VERIFIED (exact commands and observed results)
- MISSING TESTS
- MERGE READINESS: APPROVE / REQUEST CHANGES / BLOCKED, with rationale
- CONCERNS
- HANDOFF: recommended next engineering task

## Acceptance criteria

A useful review cites the exact PR head SHA, inspects the actual diff, gives actionable findings with paths/line numbers, and distinguishes confirmed defects from risks or questions. If no defects are found, explain which invariants and test cases support that conclusion. Formal approval is only appropriate after all blocking findings are resolved and the exact head has passing required CI.
