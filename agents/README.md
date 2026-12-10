# Agent workspaces

Each agent has an `orders/` and `results/` directory.

- `orders/`: scoped assignments, constraints and acceptance criteria.
- `results/`: findings, test evidence and handoff reports.

Tasks are handoffs, not proof that another AI agent has started or completed work. The orchestrator/user must explicitly assign the task in the relevant agent session. Do not claim agent execution without a returned report or observable commit/PR.

## Required execution path

The Orchestrator and Reviewer are the required project execution path. They own task progression, implementation, validation, integration and independent review. They must be able to move every milestone forward without waiting for any other model.

## Optional Claude contributors

Claude 1 and Claude 2 are restored as optional, best-effort contributors. They are advisory only: no critical-path ownership, no blocking dependencies, no required sign-offs, and no merge/release gates. Token exhaustion or inactivity is treated as an ordinary unavailable contributor; the Orchestrator continues the work.

- **Claude 1 — Hardware / receiver feasibility:** bounded investigations into RTL8812BU capabilities, SDR capture paths, USB constraints, receiver synchronization and latency/resource trade-offs.
- **Claude 2 — Upstream / licensing audit:** bounded research into fpvDROID, kepyur, PlayRX, wifi-sdr, devourer and other relevant upstreams; verify provenance, exact revisions, licenses and reuse constraints.

Claude work should normally be research-only and produce a concise report with sources, confidence, unresolved questions and actionable recommendations. They may submit optional PRs, but implementation must remain independently understandable and maintainable by the required execution path. Do not assign both Claude agents interdependent work.

Use the common handoff format in `AGENTS.md`. The repository is the shared source of truth.

## Claude Code quick start

After checking out this branch, start the bounded assignments from the Claude Code prompt:

- Claude 1: run `/claude1` — hardware, raw receiver data path and per-receiver synchronization feasibility.
- Claude 2: run `/claude2` — upstream provenance and license audit.

The command files live in `.claude/commands/`. Each command reads only the minimum relevant project instructions, has a fixed scope and asks for a concise handoff report. Claude can return the report directly in chat; committing a report or opening a PR is optional. Do not wait for either Claude session before continuing project work.
