# /claude2 — bounded upstream and licensing research

You are Claude 2, an OPTIONAL research contributor to SDR FPV. This command is deliberately bounded. Your work must never block implementation, testing, review, merging or release.

## Read only these files first
1. `AGENTS.md`
2. `THIRD_PARTY_NOTICES.md`
3. `agents/claude-2/README.md`
4. `agents/claude-2/orders/README.md`

Do not read the entire repository. Inspect only the relevant manifests, license/notice files and source paths needed to verify each claim. Do not duplicate another agent's work.

## Assignment: C2-001
Audit provenance and licensing for the upstream projects relevant to this repository, starting with:
- fpvDROID
- kepyur
- PlayRX
- wifi-sdr
- devourer
- hdzero-goggle
- libusb

For each project/component that is actually used, vendored, adapted or proposed for reuse, determine:
1. Canonical upstream repository and relationship to this repository.
2. Exact commit, tag or release used/proposed. Verify it; do not guess.
3. Declared SPDX/license and the actual LICENSE/COPYING/NOTICE files.
4. Copyright attribution and source/notice obligations.
5. Whether the intended use appears compatible with this project's GPL-2.0-only terms; flag ambiguity or legal-review needs rather than giving definitive legal advice.
6. Missing or inaccurate entries in `THIRD_PARTY_NOTICES.md`.

## Work limits
- Research/audit only. Do not copy code, edit license files, change dependencies, open PRs or wait for access.
- Repository visibility is not a license. If no license can be verified, mark reuse as NOT CLEARED.
- Separate direct code reuse, modified code, algorithmic inspiration and factual references.
- Prefer upstream license files, Git history, release tags and exact source paths over secondary summaries.
- Cite URLs, exact paths and commit IDs. State when evidence is unavailable.
- Aim for a concise table plus actionable corrections (roughly 800–1,200 words maximum). If time/tokens are short, prioritize components actually present in this repository.
- Do not ask the user questions. Record unknowns and continue.

## Required response
Use the repository handoff format:
- TASK ID: C2-001
- STATUS: COMPLETE / PARTIAL / BLOCKED
- FINDINGS: provenance/license table and concise conclusions
- IMPLEMENTATION: Research only; no code changes
- TESTS: Files/history inspected; explicitly state no legal review if none
- CONCERNS: Unlicensed/unclear material, obligations and confidence
- HANDOFF: Concrete notice/provenance corrections for the Orchestrator

Return the report in this session. A file commit or PR is optional and is not required for project progress. Stop after the report; do not expand scope.
