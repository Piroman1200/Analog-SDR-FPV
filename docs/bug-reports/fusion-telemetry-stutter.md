## Bug report / implementation scope

**Observed behaviour**
- In Fusion mode, A/B antenna quality and independently decoded A/B telemetry are reported as N/A despite reception being active.
- The displayed image periodically stutters/freezes, with intervals reported around 0.3–2 seconds.
- The issue appeared in the period following Fusion multithreading and crash-hardening changes. Fusion no longer crashes in the latest observed build, but visual output remains unstable.

**Expected behaviour**
- A/B telemetry reflects each receiver/decoder independently and remains bounded/low-overhead.
- Fusion produces continuous output without periodic whole-screen stalls.
- Diagnostics distinguish receiver starvation, decoder backlog, field-assembly rejection, synchronization loss and render/presentation stalls.

**Investigation starting points**
- `native/dsp/fusion_line_runtime.cpp`, `fusion_line_pipeline.cpp`.
- `native/radio/radio_status.cpp` and JNI telemetry export.
- Fusion worker queues, field assembler and render hand-off.

**Acceptance criteria**
1. Identify and fix the root cause of missing A/B telemetry; no fabricated fallback values.
2. Add bounded counters/timing for A/B queue depth, drops, decode progress, field assembly and frame presentation.
3. No unbounded allocations or per-frame logging in the hot path.
4. Add deterministic regression tests for worker starvation, queue pressure and timestamp/field discontinuities.
5. Demonstrate stable replay/automated output; separate physical-device validation from CI claims.

**Status**
Draft tracking PR only. No implementation is included yet; this PR records the defect and acceptance criteria for a focused implementation.