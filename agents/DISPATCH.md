# Agent dispatch board

Repository: https://github.com/Piroman1200/Analog-SDR-FPV
Baseline: `main` (fpvDROID fork). Read `AGENTS.md` before work.

GitHub Issues are enabled and are the canonical task tracker. The Markdown task orders below remain the detailed technical specifications. Creating an issue does **not** launch an external model; the user/orchestrator must assign each issue in the corresponding model session.

## Parallel work packages

| Priority | Suggested model/session | Issue | Task order | Expected output |
|---|---|---|---|---|
| P0 | Claude session A | [#2 HW-001](https://github.com/Piroman1200/Analog-SDR-FPV/issues/2) | [Hardware feasibility](claude-1/orders/001-hardware-feasibility.md) | [Report](claude-1/results/001-hardware-feasibility.md) |
| P0 | Claude session B | [#3 HW-002](https://github.com/Piroman1200/Analog-SDR-FPV/issues/3) | [Video path and latency](claude-1/orders/002-video-path-latency.md) | [Report](claude-1/results/002-video-path-latency.md) |
| P0 | Another capable model | [#4 UP-001](https://github.com/Piroman1200/Analog-SDR-FPV/issues/4) | [Upstream/license audit](claude-2/orders/001-upstream-audit.md) | [Report](claude-2/results/001-upstream-audit.md) |
| P0 | Independent reviewer model | [#5 REV-001](https://github.com/Piroman1200/Analog-SDR-FPV/issues/5) | [Baseline review](chatgpt-reviewer/orders/001-baseline-review.md) | [Report](chatgpt-reviewer/results/001-baseline-review.md) |
| P1 | Another capable model | [#6 UP-002](https://github.com/Piroman1200/Analog-SDR-FPV/issues/6) | [Multi-receiver study](claude-2/orders/002-multi-receiver-study.md) | [Report](claude-2/results/002-multi-receiver-study.md) |
| P1 | Another capable model | [#7 TEST-001](https://github.com/Piroman1200/Analog-SDR-FPV/issues/7) | [Replay/regression strategy](claude-2/orders/003-replay-regression-strategy.md) | [Report](claude-2/results/003-replay-regression-strategy.md) |
| P1 | Orchestrator model | [#8 ORCH-001](https://github.com/Piroman1200/Analog-SDR-FPV/issues/8) | [Integration plan](chatgpt-orchestrator/orders/001-integration-plan.md) | [Report](chatgpt-orchestrator/results/001-integration-plan.md) |

## Execution order and dependencies

1. Start HW-001, HW-002, UP-001 and REV-001 in parallel. They are read-only audits; no application code changes.
2. Start UP-002 and TEST-001 in parallel. They may inspect source immediately but should use HW-001/HW-002 findings when available.
3. ORCH-001 consolidates all reports. It must label unresolved conflicts and must not invent consensus.
4. Only after the audits are reviewed should the orchestrator propose a separate, narrowly scoped implementation task.

## Required model handoff

For each task:
1. Read `AGENTS.md`, the task order and relevant source files.
2. Work from a fresh clone of this repository's `main`.
3. Create a dedicated branch named `agent/<task-id>-<short-description>`.
4. Keep audit/research tasks read-only with respect to application source. Write the requested report under the specified `results/` path.
5. Cite primary sources and exact commit SHAs. Separate VERIFIED FACTS, MEASURED RESULTS, ASSUMPTIONS and UNKNOWNs.
6. Open a focused PR. Include commands, test outcomes and limitations. Do not merge.
7. Update the linked GitHub issue with progress and final report/PR links. Do not modify another task's order or results. Do not overwrite another agent's branch.

## Integration gates

- No application implementation before the baseline, hardware path, DSP path and licensing risks are understood.
- No blanket license claim based only on repository lineage. If a dependency's license is unclear, mark reuse BLOCKED.
- No phase-coherent IQ combining claims for independent dongles without evidence of RF/sample-clock synchronization.
- Preserve single-receiver behaviour as the baseline.
- The orchestrator must review every report for evidence quality and contradictions before recommending implementation.

## Current status

All seven issues are open and the task orders are prepared. Tasks are not considered started until a model session accepts the assignment; complete only after its report/PR is available and reviewed.
