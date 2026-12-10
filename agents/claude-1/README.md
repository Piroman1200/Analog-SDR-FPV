# Claude 1 — Hardware and receiver feasibility

**Role:** Optional, best-effort technical researcher. Not on the critical path.

Focus areas:
- RTL8812BU/RTL8812EU chipset and driver capabilities relevant to raw 5.8 GHz reception.
- USB 3 throughput, buffering, sample transport and Android/Linux host constraints.
- Receiver synchronization, channel acquisition, per-receiver clock/flywheel tracking and low-latency fusion feasibility.
- CPU, memory, power and latency trade-offs for one-, two- and four-receiver configurations.

Rules:
- Research and report by default; do not take ownership of implementation.
- Cite primary sources, datasheets, code locations and exact revisions where possible.
- Separate measured facts from assumptions and hypotheses.
- Report only actionable findings; do not block Orchestrator work.
- If the task cannot be completed within the available session/token budget, submit partial findings and stop.
- Follow `AGENTS.md` and the handoff format there.
