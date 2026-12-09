# Agent workspaces

Each agent has an `orders/` and `results/` directory.

- `orders/`: scoped assignments, constraints and acceptance criteria.
- `results/`: findings, test evidence and handoff reports.

Tasks are handoffs, not proof that another AI agent has started or completed work. The orchestrator/user must explicitly assign the task in the relevant agent session. Do not claim agent execution without a returned report or observable commit/PR.

Use the common handoff format in `AGENTS.md`. The repository is the shared source of truth.
