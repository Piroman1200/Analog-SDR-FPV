# Agent workspaces

Each active agent has an `orders/` and `results/` directory.

- `orders/`: scoped assignments, constraints and acceptance criteria.
- `results/`: findings, test evidence and handoff reports.

Current roles and assignments are maintained in [DISPATCH.md](DISPATCH.md):
- ChatGPT Orchestrator: technical lead, implementation and integration.
- ChatGPT Reviewer: independent CI, regression and merge-readiness verification.
- Qwen Reviewer: independent DSP/fusion algorithm and code review.
- One optional Claude contributor: combined hardware/receiver feasibility and upstream provenance/licensing research.

The Orchestrator and Reviewer are the required execution path and must progress every milestone without waiting for another model. Qwen provides independent review. Claude is advisory and best-effort only; token exhaustion or inactivity is not a blocker.

Agent orders are handoffs, not proof that another AI has started or completed work. The orchestrator/user must explicitly assign each task in the relevant model session and verify its returned report or PR. Use the common handoff format in `AGENTS.md`. The repository is the shared source of truth.

## Optional Claude quick start

The single optional Claude contributor combines the former two Claude assignments into one bounded research task. After checking out the relevant branch, start it with:

```text
/claude
```

The command lives in `.claude/commands/claude.md`. It covers hardware/receiver feasibility and upstream provenance/licensing. A concise partial report returned directly in chat is sufficient; a commit or PR is optional. Do not wait for Claude before continuing project work.
