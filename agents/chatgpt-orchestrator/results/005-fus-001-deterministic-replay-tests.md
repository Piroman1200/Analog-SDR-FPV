# FUS-001 — Deterministic replay test plan for line-time and delayed-row contracts

- **TASK ID:** FUS-001 follow-up
- **STATUS:** TEST DESIGN ONLY — no callback implementation or tests added
- **Baseline:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **Related design:** PR #24, `agents/chatgpt-orchestrator/results/002-fusion-decoder-line-interface.md`
- **Existing test harness:** `native/tests/decoder_tests.cpp`, `native/tests/decoder_tests.h`
- **Purpose:** convert the reviewed timestamp and comb-delay semantics into deterministic, bounded regression tests before adding the completed-line callback.

## 1. Existing test infrastructure

The decoder tests already generate deterministic synthetic NTSC/PAL discriminator streams, feed them in fixed-size blocks, and validate frame pixels, strip ordering, field cadence, and `LineTimes`. The shared `feed()` helper supplies each block's final-sample timestamp as:

```cpp
kT0 + double(at + block.size() - 1) / kFs
```

This matches the decoder contract that `t_end` is the time at which sample `blk_end - 1` was taken. The current `frames_say_when_their_lines_were_taken()` test checks approximate frame span and timestamp ordering, but it does not yet test chunk-size invariance, explicit one-sample indexing, line-origin versus row-completion timestamps, or the delayed comb row's identity.

The existing harness is preferable to a wall-clock replay for these cases: generated samples and timestamps are deterministic and repeatable, and the tests do not need USB hardware or sleeping.

## 2. Timestamp mapping: pure arithmetic test

Before exposing timestamps in a line record, factor the sample-coordinate conversion into a small pure helper with a documented contract. Keep it independent of decoder state:

- Inputs: exclusive block end `blk_end`, tracked line-grid coordinate `ls` (fractional sample coordinate allowed), sample rate `fs`, and `blk_t` (time of sample `blk_end - 1`).
- Output: tracked line-origin time estimate, or invalid when `blk_t == 0`, `fs <= 0`, or inputs are non-finite / out of the supported range.
- Formula: `blk_t - ((blk_end - 1) - ls) / fs`.
- Name and documentation must say **tracked line-origin estimate**, not measured hsync edge.

Required deterministic cases:

1. **Last sample:** `ls == blk_end - 1` returns exactly `blk_t`.
2. **One sample earlier:** `ls == blk_end - 2` returns `blk_t - 1/fs`; this catches the exclusive-end off-by-one.
3. **Fractional grid:** `ls == blk_end - 1.25` returns `blk_t - 0.25/fs` within a floating-point tolerance derived from the time magnitude.
4. **Earlier line:** known integer and fractional offsets across several line periods produce the analytically expected result.
5. **Sample-rate scaling:** the same sample offset at two sample rates yields the corresponding inverse-rate time offset.
6. **Unknown time:** zero `blk_t` remains explicitly invalid; it must not be interpreted as a real epoch timestamp.
7. **Invalid arguments:** zero/negative/non-finite sample rate, non-finite `ls` or `blk_t`, and impossible sample coordinates are rejected or marked invalid according to the helper's explicit API.
8. **Large counters:** use sample coordinates above 2^32 to catch accidental narrowing; preserve integer sample counters until the fractional subtraction is needed.

Do not assert calibrated cross-device accuracy in this unit test. It validates arithmetic and indexing only.

### Live front-end timestamp-domain acceptance

The arithmetic helper's `blk_t` contract is discriminator-domain time (the time of the last discriminator sample), but the current live `Radio::on_bank()` timestamp originates at the last raw-IQ sample. The `FrontEnd::demod()` path adds FIR group delay before the discriminator samples reach the helper. The runtime integration must therefore either correct the timestamp into discriminator-sample time before calling the helper, or carry the known digital delay into the cross-source offset calibration.

Add end-to-end synthetic integration coverage for both configured input paths:

- **20 MS/s:** include the active `ChannelFilter` path's 11-discriminator-sample alignment delay (0.55 µs); verify the bypass configuration separately if it is supported.
- **40 MS/s:** include the 23-tap halfband decimator's 11-raw-sample delay (0.275 µs) plus the 11-discriminator-sample `ChannelFilter` alignment delay at 20 MS/s (0.55 µs), for 0.825 µs total when that channel-filter path is active.
- Confirm the helper receives a timestamp in the same discriminator-sample clock domain as `ls`; the pure arithmetic tests above do not establish this live-path property.
- Verify that changing the input-rate/filter path either applies the corresponding correction or resets/recalibrates the relative source-time offset. Do not label the output a calibrated source timestamp until this test passes.

## 3. Decoder replay: block-boundary invariance

Add a helper that feeds the same generated `Signal` using configurable block sizes while calculating each block's timestamp from its actual last sample. Run the same signal through fresh decoder instances with these block sizes:

- 1 sample (edge case; use a short signal because this is intentionally expensive);
- 257 samples (non-power-of-two boundary);
- 4096 samples (current baseline);
- 8191 samples (different large boundary);
- one block containing the entire test signal.

For NTSC and PAL, and for comb disabled/enabled:

- compare final frame pixels exactly against the 4096-sample baseline;
- compare frame count, frame dimensions, strip boundaries and `LineTimes`;
- assert timestamps remain ordered and valid when supplied;
- assert the timestamp associated with a given emitted frame does not depend on where decode blocks happened to end.

If one-sample feeding is too slow for the full picture generator, limit it to a short deterministic signal and keep the other sizes on the full fixture. Never weaken the test by using wall-clock timestamps.

## 4. Source-line time versus row-completion time

The new line record must distinguish three timing domains:

- **source-line time estimate:** derived from the original `LineInfo::ls` and the block timestamp convention; preserved through comb buffering and used for cross-channel line registration;
- **row-completion sample coordinate/time:** the sample-domain point at which the newest required input line has arrived and the delayed row can be drawn; derive it from the input sample sequence and the standard's lag;
- **callback host-arrival time:** when the synchronous callback happens to execute. This can move when `decode()` block sizes change and is diagnostic only.

Add assertions that these values are not silently substituted for one another:

- In notch mode, the completed record refers to the current source line.
- In comb mode, the completed record refers to the delayed middle line, while row completion occurs after the required lower neighbour has arrived.
- The source-line timestamp remains tied to the delayed middle line, not recomputed from the current input line or from callback arrival.
- Across different decode chunk sizes, compare source-line time and row-completion sample coordinate/time for the same emitted row. Do not require callback host-arrival time to be chunk-boundary invariant; record it separately if useful.
- State the exact `LineTimes` field used for row-completion time and derive it from the sample coordinate, not wall-clock scheduling.

Do not require a fixed numerical callback delay from wall clock. Derive expected sample-domain delay from the generated line sequence and the standard's lag.

## 5. Comb metadata and final-row drain

The current separator stores `Place{field, k, epoch}` and `draw()` returns only `bool`. The implementation must return the exact retained metadata for the middle row whose pixels were written. Test using unique synthetic metadata per source line (e.g. line sequence, source sample coordinate, event-time lock/holdover flags, colour-valid flag and stream epoch).

Required assertions:

| Case | Expected completed row |
|---|---|
| NTSC comb | middle row is one picture row behind newest comb input |
| PAL comb | middle row is two picture rows behind newest comb input |
| Field rollover | no row from the previous field is mislabelled as the new field |
| `sep.forget()` / stream epoch change | no stale row is emitted across the discontinuity |
| Missing ring samples | a rendered black/grey row may complete, but metadata reports missing/invalid samples |
| Invalid burst | row identity remains correct; colour validity is false |
| Final active row | the last eligible active picture row is delivered before field storage is reused or overwritten |

Test event-time metadata by changing decoder lock/holdover/colour state after the source line was inserted but before the delayed row is drawn. The emitted record must retain the original line's captured values, not the later live state.

For PAL, include both V-switch phases. Preserve the actual per-line V-switch/burst validity needed downstream; do not infer it from the delayed draw event.

## 6. Single-receiver regression / callback opt-in

The optional callback must be disabled by default. With it disabled:

- output pixels are byte-identical to the current baseline;
- `FrameSink` callback count and order are unchanged;
- strip `y0/y1` boundaries are unchanged;
- `LineTimes` values are unchanged;
- decoder statistics and sync acquisition/rephase counts are unchanged.

With callback enabled but a callback that only records metadata:

- existing `FrameSink` output remains identical;
- callback order is deterministic;
- callback pixel pointer is only consumed during callback invocation;
- no callback can retain a pointer into decoder-owned field storage after return.

Do not add full-frame copies to make this test pass. The callback's consumer-side copy/slot ownership belongs to the bounded fusion ring.

## 7. Two-decoder independence test

Feed two fresh decoder instances concurrently or in an interleaved deterministic schedule:

- decoder A receives clean NTSC;
- decoder B receives PAL or a deliberately interrupted/re-phased NTSC stream.

Assert that loss/reacquisition, field sequence, stream epoch and line metadata in B do not change A's output or counters. Do not compare local field sequence or line indices as shared identities.

This is a decoder isolation test, not a proof of clock synchronisation between independent physical adapters.

### 7.1 Runtime-owned identity generations

`stream_epoch` is decoder-local re-phase state; it is not a substitute for either the lifetime of the input stream or the lifetime of the decoder object. The completed-line record and downstream fusion queue must carry three distinct identity dimensions:

- **input-stream generation:** owned by the receiver/runtime and advanced whenever the input continuity contract is broken (for example, a bank-sequence gap, receiver restart, or explicit stream replacement). It can advance while the decoder's `stream_epoch` remains unchanged.
- **decoder-instance generation:** owned by the runtime/coordinator and changed whenever a Decoder instance is destroyed/replaced. It must not be generated solely from counters that restart with a newly constructed Decoder.
- **decoder `stream_epoch`:** the existing decoder-local re-phase epoch, retained for diagnostics and decoder-state boundaries.

The record's source identity is therefore at least `(adapter/source identity, input_stream_generation, decoder_instance_generation, stream_epoch, field_sequence, line_idx)`. Local sequence values are meaningful only within the corresponding generations. Do not treat equality of `field_sequence`, `line_idx`, or `stream_epoch` across generations as proof that two records belong together.

Add these deterministic tests:

1. **Input discontinuity without re-phase:** enqueue several pre-gap completed-line records, advance only `input_stream_generation`, keep `stream_epoch` unchanged, then feed post-gap lines. Assert that no old record can pair with, delay, or be emitted as part of the new generation.
2. **Receiver restart:** simulate a receiver restart by advancing `input_stream_generation` and resetting the input sequence. Verify that pending records from the old generation are discarded before fusion.
3. **Decoder replacement:** queue records from decoder instance generation A, destroy/replace the decoder, then use generation B with deliberately restarted `field_sequence`, `line_idx`, and `stream_epoch` values. Assert that generation-A records are rejected even when every decoder-local counter matches.
4. **Two-source equal counters:** feed two source identities with equal local field/line/epoch counters but distinct source or generation identities. Assert no cross-source match is possible.
5. **Independent changes:** advance B's input generation and replace B's decoder while A continues uninterrupted. Assert A's records, output and counters remain unchanged.

Use synthetic monotonically assigned generation IDs in the test fixture. The runtime, not a freshly constructed Decoder, owns decoder-instance generation. Advance the relevant generation before publishing the first row from the new generation, and invalidate pending old-generation candidates before matching. These tests are synchronous and require no physical USB restart, wall-clock delay, or hardware.

## 8. Bounded replay / CI requirements

- Keep synthetic decoder tests synchronous and bounded; no sleeps or real-time pacing.
- If recorded RF/IF replay is added later, define a fixed fixture list and deterministic sample/timestamp metadata. A missing fixture must be a clear skip/failure according to CI policy, not a silent pass.
- A replay executable must return non-zero on assertion failure and have a hard CI timeout.
- Test output should identify standard, comb mode, block size, fixture and failed invariant.
- Keep hardware-only USB, RF and display timing tests separate from hardware-free PR gates.

## 9. Acceptance gates

1. Pure timestamp helper arithmetic tests pass, including the exclusive-end one-sample case and fractional sample coordinates.
2. Existing decoder suite passes unchanged.
3. Block-size replay produces identical frame pixels, equivalent source-line timestamps, and equivalent row-completion sample coordinates/times; callback host-arrival time is recorded separately and is not a chunk-invariance gate.
4. The live timestamp integration passes at 20 MS/s and 40 MS/s, with the configured FIR group-delay correction or explicit calibration bias accounted for.
5. Completed-line metadata identifies the exact delayed comb middle row for NTSC and PAL.
6. Field rollover, epoch reset and final-row drain tests pass.
7. Callback-disabled output remains byte-identical to baseline.
8. Two decoder instances demonstrate independent sync/field state.
9. Input-stream discontinuity is isolated from decoder `stream_epoch`; no pre-gap record survives into a new input generation.
10. Decoder replacement changes the runtime-owned instance generation; records from the old instance cannot match even when local counters restart at identical values.
11. Equal local counters across sources/generations never permit cross-matching.
12. CI has a bounded timeout and machine-checked pass/fail.

**Not claimed:** no implementation, build, unit-test execution, recorded RF replay, Pi 5 test or hardware validation is included in this design deliverable.

