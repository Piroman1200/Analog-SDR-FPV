# Agent dispatch board

Repository: https://github.com/Piroman1200/Analog-SDR-FPV
Baseline: `main` (fpvDROID fork). Read `AGENTS.md` before work.

This board defines handoffs for external model sessions. It does **not** launch those models. The user/orchestrator must paste or otherwise assign each order in the corresponding model session and bring back its report or PR.

## Parallel work packages

| Priority | Suggested model/session | Task | Order | Output |
|---|---|---|---|---|
| P0 | Claude session A | RTL8812BU adapter and USB acquisition feasibility | [HW-001](claude-1/orders/001-hardware-feasibility.md) | [001-hardware-feasibility.md](claude-1/results/001-hardware-feasibility.md) |
| P0 | Claude session B | Trace DSP/video pipeline and establish latency measurement protocol | [HW-002](claude-1/orders/002-video-path-latency.md) | [002-video-path-latency.md](claude-1/results/002-video-path-latency.md) |
| P1 | Claude session A | Per-channel decoder synchronization and line-interface audit | [FUS-001](claude-1/orders/003-fusion-decoder-line-interface.md) | [003-fusion-decoder-line-interface.md](claude-1/results/003-fusion-decoder-line-interface.md) |
| P1 | Claude session B | Cross-channel line registration and drift study | [FUS-002](claude-2/orders/004-fusion-cross-channel-alignment.md) | [004-fusion-cross-channel-alignment.md](claude-2/results/004-fusion-cross-channel-alignment.md) |
| P1 | Claude session C / another capable model | Pixel-region selector, quality metrics and colour correctness | [FUS-003](claude-3/orders/001-pixel-region-fusion-selector.md) | [001-pixel-region-fusion-selector.md](claude-3/results/001-pixel-region-fusion-selector.md) |
| P0 | Another capable model | Audit upstream code, dependencies and licenses | [UP-001](claude-2/orders/001-upstream-audit.md) | [001-upstream-audit.md](claude-2/results/001-upstream-audit.md) |
| P1 | Another capable model | Evaluate independent multi-receiver diversity/fusion | [UP-002](claude-2/orders/002-multi-receiver-study.md) | [002-multi-receiver-study.md](claude-2/results/002-multi-receiver-study.md) |
| P1 | Another capable model | Build/replay/regression strategy | [TEST-001](claude-2/orders/003-replay-regression-strategy.md) | [003-replay-regression-strategy.md](claude-2/results/003-replay-regression-strategy.md) |
| P0 | Independent reviewer model | Review baseline transfer and task quality | [REV-001](chatgpt-reviewer/orders/001-baseline-review.md) | [001-baseline-review.md](chatgpt-reviewer/results/001-baseline-review.md) |
| P1 | Orchestrator model | Integrate findings into staged technical roadmap | [ORCH-001](chatgpt-orchestrator/orders/001-integration-plan.md) | [001-integration-plan.md](chatgpt-orchestrator/results/001-integration-plan.md) |

## Execution order and dependencies

1. Start HW-001, HW-002, UP-001 and REV-001 in parallel. They are read-only audits; no application code changes.
2. Start UP-002 and TEST-001 in parallel. They may inspect source immediately but should use HW-001/HW-002 findings when available.
3. Start FUS-001, FUS-002 and FUS-003 in parallel as focused fusion design audits. FUS-001 maps the decoder line handoff; FUS-002 specifies registration across independently flying decoder clocks; FUS-003 specifies local region selection and colour safety. They must exchange assumptions through their reports, not modify one another's orders.
4. ORCH-001 consolidates all reports. It must label unresolved conflicts and must not invent consensus.
5. Only after the audits are reviewed should the orchestrator propose a separate, narrowly scoped implementation task.

## Required model handoff

For each task:
1. Read `AGENTS.md`, the task order and relevant source files.
2. Work from a fresh clone of this repository's `main`.
3. Create a dedicated branch named `agent/<task-id>-<short-description>`.
4. Keep audit/research tasks read-only with respect to application source. Write the requested report under the specified `results/` path.
5. Cite primary sources and exact commit SHAs. Separate VERIFIED FACTS, MEASURED RESULTS, ASSUMPTIONS and UNKNOWNs.
6. Open a focused PR. Include commands, test outcomes and limitations. Do not merge.
7. Do not modify another task's order or results. Do not overwrite another agent's branch.

## Integration gates

- No application implementation before the baseline, hardware path, DSP path and licensing risks are understood.
- No blanket license claim based only on repository lineage. If a dependency's license is unclear, mark reuse BLOCKED.
- No phase-coherent IQ combining claims for independent dongles without evidence of RF/sample-clock synchronization.
- Every physical receiver keeps its own flywheel/PLL, vertical/field tracking and holdover state. Cross-channel alignment is a separate downstream stage and must not couple decoder loops.
- Fusion selects whole decoded pixel values in small spatial regions; it does not blend unrelated composite/chroma waveforms.
- Preserve single-receiver behaviour as the baseline.
- The orchestrator must review every report for evidence quality and contradictions before recommending implementation.

## Current status

All listed tasks are prepared, not started. A task is considered started only after a model session accepts it; complete only after its report/PR is available and reviewed.
