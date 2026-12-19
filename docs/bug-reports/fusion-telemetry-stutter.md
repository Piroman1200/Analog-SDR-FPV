## Bug report / implementation scope

**Observed behaviour**
- Fusion mode previously reported A/B quality and independent decoder telemetry as N/A despite active reception.
- The image periodically stutters/freezes, with reported intervals around 0.3–2 seconds.
- Fusion no longer crashes in the latest observed build, but visual output remains unstable.

**Expected behaviour**
- Independent A/B telemetry without fabricated fallback values.
- Continuous Fusion output.
- Diagnostics that distinguish receiver starvation, decoder backlog, field-assembly loss, synchronization loss and render/presentation stalls.

## Findings on PR #234 head

- Rolling A/B output contribution and independent A/B quality sample counters are implemented.
- Detailed queue, decoder, Fusion and field-assembly telemetry is emitted only during explicit diagnostic capture.
- Fusion line queues are fixed at 128 records per lane (`kFusionLineQueueCapacity` in `native/dsp/fusion_line_runtime.h`). At nominal PAL line cadence (625 lines × 25 fields/s = 15,625 line callbacks/s), this is approximately 8.2 ms of buffering per lane. A 0.3–2 s worker pause would correspond to roughly 4,700–31,250 incoming lines per lane if callbacks continue at line cadence. This is a capacity calculation, not a measured device event.
- Capture telemetry exposes per-lane queue depth, high-water mark, overflow count and last overflow timestamp, plus decoder/Fusion/frame-output stage timings and field-assembler counters.
- PR #235 separately fixes a shared renderer copy/damage-range defect consistent with stale or moving raster bands. It does not prove or resolve the 0.3–2 s Fusion worker/output stalls.

## Acceptance criteria

1. Keep A/B quality and contribution telemetry valid, independent and bounded.
2. Keep comprehensive counters and stage timings on the explicit capture-only path.
3. Identify the reported stall from deterministic replay or capture evidence before changing queue capacity or scheduling policy.
4. Add deterministic regression coverage for worker scheduling pauses, queue pressure, timestamp discontinuities and recovery.
5. Demonstrate stable replay/automated output; separate physical-device validation from CI claims.

## Current status

- Telemetry implementation and regression coverage are present.
- Duplicate Android diagnostic property declarations were fixed.
- Native and Android GitHub Actions passed on `577f6176ae5b446cf27eb57410f6587584a13ff3`; these runs predate this documentation-only commit.
- Current tests do not reproduce the reported 0.3–2 s stall at realistic line cadence.
- No root-cause fix for that stall is claimed. Increasing the queue blindly would impose substantial memory cost because each queued record carries a full decoded row.
- Keep this PR draft / not ready for review until deterministic stall reproduction and a scoped root-cause fix are complete, or the user explicitly accepts a telemetry-only scope.
