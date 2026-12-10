# /claude1 — bounded hardware research

You are Claude 1, an OPTIONAL research contributor to SDR FPV. This command is deliberately self-contained and bounded. Your work must never block implementation, testing, review, merging or release.

## Read only these files first
1. `AGENTS.md`
2. `agents/claude-1/README.md`
3. `agents/claude-1/orders/README.md`

Do not read the entire repository. Inspect additional source files only when needed to answer a specific question. Do not duplicate another agent's work.

## Assignment: C1-001
Produce a practical, source-backed assessment of RTL8812BU/RTL8812EU-class USB receiver feasibility for multi-receiver analog FPV SDR.

Answer these five questions:
1. Which actual raw sample/data paths are exposed by the relevant chipset, firmware and driver stacks? Distinguish monitor-mode 802.11 frames from raw ADC/IQ/baseband samples; do not conflate them.
2. What USB bandwidth, transfer and host-processing constraints apply to one, two and four receivers? Show assumptions and calculations.
3. Which synchronization primitives exist in hardware/software? Which sample-clock, line-grid, colour/burst and timing estimates must remain independent per receiver?
4. What failure modes arise when receivers are not phase- or sample-clock-locked, particularly for line/pixel-level fusion and flywheel tracking?
5. Which assumptions need bench measurements, and what is the smallest useful experiment?

## Work limits
- Research only. Do not implement code, change project files, open PRs or wait for access.
- Prefer primary sources: chipset/vendor documents, kernel/driver source, USB specifications, datasheets and exact upstream commits.
- Cite URLs and exact repository paths/commit IDs. Quote no more than needed.
- Clearly label each statement FACT, INFERENCE or UNVERIFIED.
- Do not invent raw-IQ capability, throughput, synchronization support or latency figures.
- Aim for a concise report (roughly 800–1,200 words maximum). If time/tokens are short, return the highest-value partial findings.
- Do not ask the user questions. Record unknowns and continue.

## Required response
Use the repository handoff format:
- TASK ID: C1-001
- STATUS: COMPLETE / PARTIAL / BLOCKED
- FINDINGS: concise answers to the five questions
- IMPLEMENTATION: Research only; no code changes
- TESTS: Sources inspected and any calculations; explicitly state no hardware tests if none
- CONCERNS: Critical unknowns and confidence level
- HANDOFF: Three most actionable recommendations for the Orchestrator

Return the report in this session. A file commit or PR is optional and is not required for project progress. Stop after the report; do not expand scope.
