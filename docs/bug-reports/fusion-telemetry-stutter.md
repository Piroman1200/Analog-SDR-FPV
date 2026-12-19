## Bug report / implementation scope

**Observed behaviour**
- In Fusion mode, A/B antenna quality and independently decoded A/B telemetry were reported as N/A despite reception being active.
- The displayed image periodically stutters/freezes, with intervals reported around 0.3–2 seconds.
- The issue appeared in the period following Fusion multithreading and crash-hardening changes. Fusion no longer crashes in the latest observed build, but visual output remains unstable.

**Expected behaviour**
- A/B telemetry reflects each receiver/decoder independently and remains bounded/low-overhead.
- Fusion produces continuous output without periodic whole-screen stalls.
- Diagnostics distinguish receiver starvation, decoder backlog, field-assembly rejection, synchronization loss and render/presentation stalls.

## Findings on PR #234 head

- A/B output contribution and independent A/B quality sample counters are maintained in the runtime and exposed through routine status / capture diagnostics without fabricating missing samples.
- Detailed queue, decoder, Fusion and field-assembly telemetry is emitted only during an explicit diagnostic capture.
- The Fusion line queues are fixed at 128 records per lane (\`kFusionLineQueueCapacity\` in \`native/dsp/fusion_line_runtime.h\`). At nominal PAL line cadence (625 lines × 25 fields/s = 15,625 line callbacks/s), this is approximately 8.2 ms of buffering per lane. A 0.3–2 s worker pause would correspond to roughly 4,700–31,250 incoming lines per lane if callbacks continue at line cadence. This is a capacity calculation, not a measured device event.
- The capture already exposes per-lane queue depth, high-water mark, overflow count and last overflow timestamp, plus decoder/fusion/frame-output stage timings and field-assembler counters. These measurements can distinguish a worker/queue stall from upstream decoder starvation or downstream render delay.
- PR #235 separately fixes a shared renderer copy/damage-range defect. That defect is consistent with stale or moving raster bands, but it does not prove or resolve the 0.3–2 s Fusion worker/output stalls.

## Acceptance criteria

1. Keep A/B quality and contribution telemetry valid, independent and bounded; do not fabricate fallback values.
2. Keep comprehensive counters and stage timings on the explicit capture-only path.
3. Identify the 0.3–2 s stall source from deterministic replay or capture evidence before changing queue capacity or scheduling policy.
4. Add deterministic regression coverage for worker scheduling pauses, queue pressure, timestamp discontinuities and recovery.
5. Demonstrate stable replay/automated output; separate physical-device validation from CI claims.

## Current status

- Telemetry implementation and regression coverage are present.
- The duplicate Android diagnostic property declarations were fixed.
- Exact-head native and Android GitHub Actions workflows pass on \`577f6176ae5b446cf27eb57410f6587584a13ff3\`.
- The current tests do not yet reproduce the reported 0.3–2 s stall at realistic line cadence.
- No root-cause fix for that stall is claimed. Do not increase the queue blindly: buffering hundreds of milliseconds of full-width decoded rows would have a substantial memory cost.
- Keep this PR draft / not ready for review until deterministic stall reproduction and a scoped root-cause fix are complete, or until the user explicitly accepts a telemetry-only scope.
