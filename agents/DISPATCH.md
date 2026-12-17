# Agent dispatch board

Repository: https://github.com/Piroman1200/Analog-SDR-FPV
Baseline: `main`. Every agent must read `AGENTS.md` before work.

This board defines assignments and handoffs; it does not launch model sessions. The user/orchestrator assigns work in each model session and verifies the returned report, commit or PR. A listed task is not evidence that an agent is running.

## Active roles

| Agent | Role | Owns | Must not |
|---|---|---|---|
| ChatGPT — Orchestrator | Technical lead and implementation owner | Task breakdown, implementation, integration, roadmap/issues/PRs | Self-approve PRs or bypass branch protection |
| ChatGPT — Reviewer | CI and integration reviewer | Exact-head builds/tests, regressions, licensing and merge-readiness review | Approve without inspecting the exact diff and evidence |
| Qwen — Independent Reviewer | Independent DSP/fusion code reviewer | Algorithm correctness, timing, metadata, image quality and concurrency review | Push to another agent's branch, implement the reviewed task, or approve its own work |
| Claude — Optional Contributor | Best-effort research contributor | Combined hardware/receiver feasibility and upstream provenance/licensing research | Own critical-path work, block progress, or act as a required sign-off |

Claude is one optional role combining the former two Claude assignments. Token exhaustion or inactivity must not block work. The Orchestrator and Reviewer are the complete required execution path.

## Current assignments

| Priority | Agent | Task | Order / reference | Output |
|---|---|---|---|---|
| P0 | Qwen | Independently review completed-line sink, timestamp integration and readiness for cross-channel alignment | [QWEN-001](qwen-reviewer/orders/001-fus-005-review.md), [PR #49](https://github.com/Piroman1200/Analog-SDR-FPV/pull/49), [PR #44](https://github.com/Piroman1200/Analog-SDR-FPV/pull/44) | Evidence-backed review report and exact-head findings |
| P0 | ChatGPT — Orchestrator | Resolve PR #49 CI/API precision defects; integrate #44 helper and deterministic decoder tests | [PR #49](https://github.com/Piroman1200/Analog-SDR-FPV/pull/49), [PR #44](https://github.com/Piroman1200/Analog-SDR-FPV/pull/44) | Focused implementation PR with passing native CI |
| P0 | ChatGPT — Reviewer | Independently verify native CI, sanitizer coverage and merge readiness on exact PR heads | Relevant implementation PRs | Verified test evidence and independent GitHub review |
| P1 | Claude — Optional Contributor | Combined receiver hardware feasibility and upstream provenance/licensing research | [Unified order](../.claude/commands/claude.md) | Concise partial/full research handoff; chat response is sufficient |

## Product scope and execution order

The first testable prototype is **Android + one host-facing USB dongle/device exposing two independent receiver/video channels**. It is not a two-dongle design. Raspberry Pi, multi-adapter scaling and four-channel work remain Phase 2 and must not block this milestone.

1. Complete a safe, tested completed-line callback contract and source-line timestamp handling (FUS-005 / #49, with #44 arithmetic helper).
2. Have Qwen independently review the exact implementation head and resolve correctness findings before cross-channel integration.
3. Implement line correspondence, drift tracking, bounded buffering, confidence and reacquisition for two independent streams. Do not assume shared clocks or matching local line counters.
4. Integrate pixel-region selection only after alignment metadata and deterministic replay tests are stable.
5. Validate the first milestone on Android with the single host-facing device and two logical receiver/video streams.
6. Keep multi-dongle, multi-host and Raspberry Pi work open as later extensions, not Phase 1 dependencies.

## Git and handoff rules

- Follow the [Git and integration workflow](../docs/git-workflow.md): `main` is the single shared integration/testing baseline. There is no separate testing branch.
- Every implementation task uses a dedicated feature branch and focused PR targeting `main`; never commit directly to `main`, force-push, overwrite another agent's branch or bypass protections.
- Once implementation, exact-head software checks, required independent review and branch protections pass, merge the PR into `main` so it can be tested with the rest of the project.
- Do not leave an otherwise merge-ready PR in draft or unmerged merely to await post-merge hardware/device testing. Track that validation as pending and perform it against the merged `main`.
- Draft status means implementation is still actively incomplete; it is not a holding state for a nonexistent testing branch.
- Reviewers inspect the exact head SHA and actual diff. An issue/PR conversation comment is not an approval review. A PR author must not approve their own PR.
- After merge, test the integrated `main` revision and submit regressions as focused follow-up PRs targeting `main`.
- Do not mark an agent task complete until its deliverable exists and its evidence has been reviewed.
- Reports use the common handoff format in `AGENTS.md`, including exact paths, commit SHAs, commands, test outcomes and limitations.
- Preserve GPL-2.0-only obligations and upstream notices; update `THIRD_PARTY_NOTICES.md` when adding or materially adapting third-party material.

## Legacy records

Former Claude orders and results remain historical records. The single optional Claude role uses the combined bounded order in `.claude/commands/claude.md`; do not reactivate two separate Claude sessions or make Claude a dependency.

## Status discipline

A task is READY until a model session accepts it. It is IN PROGRESS only after observable work begins. It is COMPLETE only when the deliverable exists and its evidence has been reviewed. This board is an assignment record, not proof that an external model is running.
