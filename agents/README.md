# Agent workspaces

Each active agent has an `orders/` and `results/` directory.

- `orders/`: scoped assignments, constraints and acceptance criteria.
- `results/`: findings, test evidence and handoff reports.

Current roles and assignments are maintained in [DISPATCH.md](DISPATCH.md):
- ChatGPT Orchestrator: technical lead, implementation and integration.
- ChatGPT Reviewer: independent CI, regression and merge-readiness verification.
- Qwen Reviewer: independent DSP/fusion algorithm and code review.

Former Claude orders/results are retained as historical records, not active assignments. Agent orders are handoffs, not proof that another AI has started or completed work. The orchestrator/user must explicitly assign each task in the relevant model session and verify its returned report or PR.

The repository is the shared source of truth. Follow the common handoff format in `AGENTS.md`.
