## Bug report / implementation scope

**Observed behaviour**
- Fusion mode previously reported A/B quality and independent decoder telemetry as N/A despite active reception.
- The image periodically stutters/freezes, with reported intervals around 0.3–2 seconds.
- Fusion no longer crashes in the latest observed build, but visual output remains unstable.

**Scope of this PR**
- Restore truthful A/B contribution and independent quality telemetry.
- Keep detailed diagnostics dormant outside an explicit diagnostic capture.
- Expose bounded queue pressure, stage timings and field-assembly counters needed to localize a later captured stall.
- Add deterministic PAL/NTSC queue-pressure and timestamp-recovery regression coverage.

This PR is a diagnostics and observability change. It does **not** claim to fix the reported periodic stutter; the actual device-side cause must be identified from a capture and addressed in a focused follow-up if the evidence points to a source defect.

## Findings

- Rolling A/B output contribution and independent A/B quality sample counters are implemented.
- Detailed queue, decoder, Fusion and field-assembly telemetry is emitted only during explicit diagnostic capture.
- Fusion line queues are fixed at 128 records per lane (`kFusionLineQueueCapacity`). At nominal PAL line cadence (625 × 25 = 15,625 line callbacks/s), this is approximately 8.2 ms of buffering per lane. A 0.3–2 s worker pause would exceed this capacity by a wide margin if callbacks continue at line cadence; this is a capacity calculation, not a measured device event.
- Capture telemetry exposes per-lane queue depth, high-water mark, overflow count and last overflow timestamp, plus decoder/Fusion/frame-output stage timings and field-assembler counters.
- PR #235 separately fixes a shared renderer copy/damage-range defect consistent with stale or moving raster bands. It does not establish the cause of the periodic Fusion stalls.

## Acceptance criteria for this PR

1. A/B output contribution and quality telemetry remain independent, bounded and truthful; unavailable samples are not fabricated.
2. Comprehensive counters and stage timings remain on the explicit capture-only path.
3. Deterministic regression coverage exercises 300 ms producer bursts at nominal PAL and NTSC decoded-row rates, fixed-capacity overflow accounting, same-generation timestamp regression rejection and clean generation/timestamp-epoch recovery.
4. Native and Android CI pass on the exact final code head.
5. The PR description distinguishes automated evidence from physical-device acceptance.

## Validation and limitations

- Existing runtime tests cover source fallback, field-boundary recovery, clock acquisition, generation races, A/B attribution and a 30-minute mixed fusion/fallback soak.
- Added deterministic PAL/NTSC producer-burst tests model a descheduled consumer while callbacks continue, verify the 128-record bound and exact overflow count, then verify queue recovery after a decoder-generation/timestamp-epoch change.
- The burst test is a deterministic queue-level model, not an actual Android scheduler pause, IQ replay or measurement of the reported 0.3–2 s device stall.
- No root-cause fix for that stall is claimed. Increasing queue capacity blindly would impose substantial memory cost because each queued record carries a full decoded row.
- Physical receiver/tablet validation remains post-merge acceptance and is not represented as CI evidence.
