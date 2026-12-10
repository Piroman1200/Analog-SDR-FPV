# TASK QWEN-001 — Independent code review of completed-line sink

STATUS: READY

## Objective
Independently review PR #46 (optional completed decoded-line sink) and determine whether its contract and implementation are safe foundations for cross-channel line alignment and pixel-region fusion.

PR: https://github.com/Piroman1200/Analog-SDR-FPV/pull/46
Related work:
- PR #44 — tracked line-origin timestamp helper
- PR #38 — RGBX pixel-region selector prototype
- Issue #14 — FUS-001 decoder sync and completed-line interface
- Issue #15 — FUS-002 cross-channel line registration and drift tracking
- Issue #16 — FUS-003 pixel-region selector and colour-safe scoring

## Scope
1. Read `AGENTS.md`, the current PR #46 diff and its tests, then inspect the relevant decoder, line-separator, comb-filter and timestamp code.
2. Trace the full metadata lifecycle: source block -> tracked line coordinate -> delayed comb candidate -> completed row -> callback.
3. Check generation/epoch invalidation, PAL/NTSC field handling, row drain, missing sample coverage, timestamp units and callback/no-callback equivalence.
4. Identify races, lifetime hazards, stale metadata, off-by-one errors, undefined behaviour and assumptions that fail when two independent decoders run concurrently.
5. Check whether the interface exposes enough information for later cross-channel alignment without implying shared clocks, shared line counters or phase-coherent IQ.
6. Review test quality and identify exact missing deterministic replay cases. Distinguish tests that compile from tests actually run.
7. Give a clear merge-readiness recommendation and a minimal list of required fixes.

## Constraints
- Review only. Do not push commits, edit PR branches or approve your own work.
- Do not assume PR #46 is correct because its author reports success.
- Do not claim native CI, sanitizer, Android or hardware tests passed unless you personally verify the evidence.
- Do not broaden scope into a rewrite or implement FUS-002/FUS-003.
- Preserve the existing single-receiver behaviour as the baseline.
- Respect GPL-2.0-only and all upstream attribution requirements. Do not copy third-party code.

## Deliverable
Create `agents/qwen-reviewer/results/001-fus-005-review.md` in a dedicated branch named `agent/QWEN-001-fus-005-review`, then open a focused PR. Use the handoff format in `AGENTS.md`.

## Required report structure
- TASK ID
- STATUS: COMPLETE / PARTIAL / BLOCKED
- REVIEWED COMMIT SHA
- FINDINGS, ordered by severity (include file and line references)
- METADATA / TIMING TRACE
- TESTS VERIFIED (exact commands and observed results)
- MISSING TESTS
- MERGE READINESS: APPROVE / REQUEST CHANGES / BLOCKED, with rationale
- CONCERNS
- HANDOFF: recommended next engineering task

## Acceptance criteria
A useful review must cite the exact PR head SHA, inspect the actual diff, provide actionable findings with paths/line numbers, and distinguish confirmed defects from risks or questions. If no defects are found, explain which invariants and test cases support that conclusion.
