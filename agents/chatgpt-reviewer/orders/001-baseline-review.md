# TASK REV-001 — Review fork baseline and project documentation

STATUS: READY

## Objective
Independently review the current fpvDROID fork baseline and project documentation.

## Scope
- Check that upstream app code, README, third-party notices and submodule metadata remain intact.
- Review project documentation for unsupported claims, especially licensing and hardware compatibility.
- Check task assignments for scope, acceptance criteria and feasible deliverables.
- Identify missing tests or CI requirements and any accidental change to the inherited Android application.

## Constraints
Do not modify application source or merge changes. Report concrete findings and severity.

## Deliverable
`agents/chatgpt-reviewer/results/001-baseline-review.md` using the handoff format in `AGENTS.md`.

## Tracking
GitHub issue: https://github.com/Piroman1200/Analog-SDR-FPV/issues/5

Review the current `main` baseline, including the merged project-context documentation. The former transfer-branch-before-merge review is obsolete.
