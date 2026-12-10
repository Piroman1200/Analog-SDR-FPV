# Agent collaboration rules

## Source of truth
- This repository is the shared source of truth. Read this file and the relevant project documentation before starting.
- The current fpvDROID codebase is the baseline. Do not re-import, replace or mass-rewrite it.
- Keep tasks small, focused and independently reviewable.

## Engineering
- Separate verified facts, measured results, assumptions and hypotheses.
- Inspect existing code before changing it; prefer the smallest viable implementation.
- Prioritize stable acquisition, low latency, correct video decoding, synchronization and low resource use.
- Avoid unnecessary dependencies, allocations, copies, threads and abstraction layers.
- Build and run relevant tests before reporting completion.
- Do not claim tests, hardware validation or compatibility that were not performed.
- Preserve the existing single-receiver behaviour while evaluating extensions.

## Agent roles and optional contributors
- The Orchestrator and Reviewer are the required execution path and must be able to advance, implement, validate and integrate the project without Claude sessions.
- Claude 1 and Claude 2 are optional, best-effort advisory contributors. Their availability, token budget, response time or completion must never block, gate, delay or become a dependency for implementation, CI, review, release or merge.
- Claude 1 focuses on hardware feasibility and RTL8812BU/SDR receiver architecture. Claude 2 focuses on upstream research, provenance and license compliance for fpvDROID, PlayRX, kepyur and related dependencies.
- Give Claude agents bounded research/review assignments with explicit questions and concise handoff reports. Prefer findings, risk lists and references over implementation. They must not own critical-path tasks or be sole reviewers/approvers.
- If a Claude agent stops or exhausts its token budget, the Orchestrator reclaims the task, records any partial findings and continues. No task may wait for a Claude response.

## Git workflow
- Work only on an assigned task and use a dedicated branch.
- Do not commit directly to `main`, force-push or overwrite another agent's work.
- Submit changes through focused pull requests.
- A PR author must not approve their own PR. Obtain at least one independent review before merging.
- Reviewers must inspect the actual diff, tests, platform impact, latency/resource impact, licensing and documentation.
- Do not merge solely because an author reports completion; verify evidence independently.
- If permissions, required checks or review tools prevent merging, do not bypass protections; report the blocker.

## Upstream and licensing
- Before reusing code, algorithms, documentation or substantial design material, identify source repository, author, license and exact commit/branch/release.
- Verify that the license permits the intended use and comply with its conditions.
- Preserve required copyright and license notices. Clearly distinguish original work from adaptations.
- Update `THIRD_PARTY_NOTICES.md` in the same PR that introduces or materially adapts third-party material.
- If licensing is absent, unclear or incompatible, do not copy the material; report the issue.

## Handoff format
Every task report must include:
- TASK ID
- STATUS: COMPLETE / PARTIAL / BLOCKED
- FINDINGS
- IMPLEMENTATION
- TESTS
- CONCERNS
- HANDOFF

Include exact paths, commit SHAs, commands and test outcomes where relevant.
