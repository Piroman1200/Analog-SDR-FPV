# Claude — Unified hardware, receiver and provenance researcher

**Role:** Single optional, best-effort research contributor. Not on the critical path.

This role combines the former Claude 1 hardware/receiver feasibility work and Claude 2 upstream/licensing audit. Start with the `/claude` command in `.claude/commands/claude.md`.

Focus areas:
- RTL8812BU/RTL8812EU chipset and driver capabilities; raw data paths versus monitor-mode Wi-Fi frames.
- USB throughput, buffering, transfer allocation and Linux/Android host constraints.
- Independent per-receiver sample-clock, line-grid, colour/burst and flywheel tracking; low-latency pixel/region fusion feasibility.
- CPU, memory, power and latency trade-offs for one-, two- and four-receiver configurations.
- Upstream provenance, exact revisions, license evidence, attribution and notice obligations for fpvDROID, kepyur, PlayRX, wifi-sdr, devourer, hdzero-goggle, libusb and components actually used by this repository.

Rules:
- Research and report only by default; do not take implementation ownership.
- Cite primary sources, exact paths, commits/tags and license files.
- Separate FACT, INFERENCE and UNVERIFIED; include confidence.
- Never recommend copying material until provenance and license are verified.
- Repository visibility is not a license; unclear material is NOT CLEARED for reuse.
- Do not block Orchestrator work. If time/tokens are short, return partial findings and stop.
- Follow `AGENTS.md` and the handoff format in the `/claude` command.
