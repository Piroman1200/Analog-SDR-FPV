# Agent workspaces

Each agent has an `orders/` and `results/` directory.

- `orders/`: scoped assignments, constraints and acceptance criteria.
- `results/`: findings, test evidence and handoff reports.

Tasks are handoffs, not proof that another AI agent has started or completed work. The orchestrator/user must explicitly assign the task in the relevant agent session. Do not claim agent execution without a returned report or observable commit/PR.

## Required execution path

The Orchestrator and Reviewer are the required project execution path. They own task progression, implementation, validation, integration and independent review. They must be able to move every milestone forward without waiting for any other model.

## One optional Claude contributor

There is exactly one optional Claude contributor. Its unified role combines:
- Hardware / receiver feasibility, including raw data paths, USB constraints, independent per-receiver synchronization and fusion.
- Upstream provenance / licensing audit, including exact revisions, license evidence, attribution and reuse constraints.

Claude is advisory only: no critical-path ownership, no blocking dependencies, no required sign-offs and no merge/release gates. Token exhaustion or inactivity is treated as an ordinary unavailable contributor; the Orchestrator continues the work. The unified assignment is deliberately bounded and should return partial findings rather than consume the entire session budget.

Use the common handoff format in `AGENTS.md`. The repository is the shared source of truth.

## Claude Code quick start

After checking out this branch, start the single combined assignment in Claude Code:

```text
/claude
```

The command lives in `.claude/commands/claude.md`. It reads only the minimum relevant project instructions, covers both hardware and licensing work, and asks for one concise handoff report. Returning findings directly in chat is sufficient; a commit or PR is optional. Do not wait for Claude before continuing project work.
