# Agent dispatch board

Repository: https://github.com/Piroman1200/Analog-SDR-FPV
Baseline: `main` (fpvDROID fork). Every agent must read `AGENTS.md` before work.

This board defines assignments and handoffs; it does not launch model sessions. The user/orchestrator assigns work in each model session and brings back the resulting report or PR.

## Active agent roles

| Agent | Role | Owns | Must not |
|---|---|---|---|
| ChatGPT — Orchestrator | Technical lead and implementation owner | Break down work, implement assigned tasks, integrate findings, maintain roadmap/issues/PRs | Self-approve its PRs or bypass branch protection |
| ChatGPT — Reviewer | CI and integration reviewer | Verify builds, tests, regressions, licensing and merge readiness | Approve without inspecting the exact diff and evidence |
| Kimi — Independent Reviewer | Independent DSP/fusion code reviewer | Independently audit algorithm correctness, timing, metadata, image quality and concurrency | Push to another agent's branch, implement the reviewed task, or approve its own work |

## Current assignments

| Priority | Agent | Task | Order | Output |
|---|---|---|---|---|
| P0 | Kimi | Independent review of completed-line sink and readiness for cross-channel alignment | [KIMI-001](kimi-reviewer/orders/001-fus-005-review.md) | `agents/kimi-reviewer/results/001-fus-005-review.md` |
| P0 | ChatGPT — Orchestrator | Finish FUS-005 integration and resolve timestamp/line-sink dependencies | [Issue #45](https://github.com/Piroman1200/Analog-SDR-FPV/issues/45), [PR #46](https://github.com/Piroman1200/Analog-SDR-FPV/pull/46) | Focused implementation PR and verified tests |
| P0 | ChatGPT — Reviewer | Independently verify native CI, sanitizer coverage and PR readiness | [PR #36](https://github.com/Piroman1200/Analog-SDR-FPV/pull/36), then review relevant implementation PRs | Evidence-backed review; no assumed approval |

## Project execution order

1. Establish a tested, stable completed-line callback contract (FUS-001 / PR #46) and deterministic source-line timestamps (FUS-004 / PR #44).
2. Use the independent Kimi review to resolve correctness risks before integrating cross-channel registration.
3. Implement FUS-002: line correspondence, drift tracking, bounded buffering, confidence and reacquisition for two independent receiver streams. Never assume shared clocks or matching local line counters.
4. Integrate FUS-003 pixel-region selection only after alignment metadata and replay tests are stable.
5. Validate the first milestone on Android with **one host-facing USB dongle/device carrying two independent receiver video streams**. No Raspberry Pi is in the current prototype scope. Do not substitute a two-dongle architecture.
6. Keep future two-dongle, multi-host and broader fusion work open; they are later extensions, not blockers for the first single-dongle prototype.

## Git and handoff rules

- Every implementation or review task uses its own branch and focused PR.
- Never commit directly to `main`, force-push, overwrite another agent's branch or merge around protections.
- Reviewers must inspect the exact head SHA and actual diff. An issue comment is not an approval review.
- A PR author must not approve their own PR. Obtain a genuinely independent GitHub review where branch rules require it.
- Do not mark an agent task complete until its report/PR exists and has been reviewed.
- Reports use the common handoff format in `AGENTS.md`, including exact paths, commit SHAs, commands, test outcomes and limitations.
- Preserve GPL-2.0-only obligations and upstream notices; update `THIRD_PARTY_NOTICES.md` when adding or materially adapting third-party material.

## Legacy assignments

The former Claude task orders and result directories are retained as historical records. Claude sessions are not currently active or required. Kimi replaces the need for a second research-only model slot; do not assign duplicate work unless the orchestrator explicitly requests it.

## Status discipline

A task is READY until a model session accepts it. It is IN PROGRESS only after observable work begins. It is COMPLETE only when the deliverable exists and its evidence has been reviewed. This board is an assignment record, not proof that an external model is running.
