# Optical latency discrepancy: suspected timestamp-origin error

## Status

Investigation proposal based on the 16 December 2026 diagnostic exports and the current `main` implementation. The leading cause below is a **testable hypothesis, not a confirmed root cause**. The adapter timestamp contract has since been verified against the pinned `third_party/wifi-sdr` source, and the independent full-frame completion defect is covered by follow-up PR #195. This PR remains focused on the unresolved first-row timestamp-origin investigation; it does not publish a corrected latency number.

## Observations

Four optical-loopback exports produced:

| Capture | First changed row | Full frame |
|---|---:|---:|
| 19:22:41 | 84.47 ms | 122.87 ms |
| 19:23:43 | 76.33 ms | 122.08 ms |
| 19:26:32 | 82.77 ms | 121.25 ms |
| 19:27:45 | 74.51 ms | 122.61 ms |
| Mean | **79.52 ms** | **122.20 ms** |

The external high-speed-camera observation was 42 frames at 960 fps = 43.75 ms, assuming those frames span the same physical start/end events. The first-row discrepancy is therefore about 35.8 ms. The exports contain one completed run apiece; their per-export MAD/spread values of zero are not evidence of zero measurement uncertainty.

The exports also report line-queue drops, but those counters describe optical line observations and do not by themselves establish dropped live-video samples or a 35.8 ms delay.

## Leading hypothesis: source-line timestamp is later than the physical source event

The optical measurement computes each row onset from `OpticalLineSample::source_line_time_s` and subtracts the target transition timestamp. It does not time the event at Android panel illumination.

The timestamp path is:

1. `Radio::on_bank()` takes a `steady_clock` callback timestamp and computes `t_sampled = now - m.end_us * 1e-6`.
2. The comment at that code explicitly says the adapter's own shipping time is subtracted but USB transfer time is not counted.
3. `FrontEnd::decode()` propagates a sample-time estimate through discriminator/filter delay corrections.
4. `Decoder::render_line()` maps the tracked PLL line-grid coordinate into `source_line_time_estimate` using `tracked_line_origin_time_from_grid()`.
5. `OpticalMeasurement::analyze()` uses the row source timestamp for first-change timing: `(onsets[1] - T) * 1000`.

**Verified adapter contract:** in the pinned `third_party/wifi-sdr` revision `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`, `BankMeta::end_us` is calculated as `end5 - target5`. It represents chip-side lateness plus the four data-chunk shipping interval. The firmware writes `end5` before sending the trailer, so this value does **not** include trailer delivery or host callback completion. It is therefore not a host callback-to-sample measurement and must not be treated as one.

This confirms that the current callback-derived timestamp does not directly measure the host callback completion relative to sample acquisition. It does **not** establish that the missing interval is 35.8 ms: the exports do not quantify that offset. A late source timestamp directly inflates the reported transition-to-row interval, but its magnitude must be measured, not assumed. No fixed USB-delay correction is justified by the current evidence.

A second possible contribution is queue residence time between bank callback, DSP/decode consumption and row callback. It must be measured separately from source-time origin: queue waiting should not be added to a source timestamp if that timestamp truly describes when the samples were acquired.

## Proposed solution

### 1. Bounded host-pipeline instrumentation — implemented (17 December 2026)

The existing optical line-capture gate now enables host timing at these boundaries:

- bank callback entry (`steady_clock`), bank enqueue and DSP dequeue;
- discriminator demodulation start/completion;
- decode-queue enqueue/dequeue and decoder start;
- completed-line callback entry, before quality-statistics work;
- decoder PLL line-grid sample coordinate, source-line estimate and row-completion estimate.

The trace carries bank generation/sequence, bank sample count and sample rate, the raw `BankMeta::end_us` value in microseconds, the exact callback-derived `t_sampled` estimate passed to the decoder, and the decoder's sample-grid coordinate. The bank identity is explicitly the **emitting bank**: a comb-filtered row can be emitted while processing a later block than the block containing its source samples. Do not treat it as the source-bank identity. All host timestamps are monotonic nanoseconds in the same `steady_clock` domain; source-line and row-completion values remain source-time estimates in seconds.

The optical JSON exposes the raw timestamps. Queue and service intervals can be derived without conflating them:

- bank queue residence: `dspDequeueNs - bankEnqueueNs`;
- receiver callback/copy-to-enqueue interval: `bankEnqueueNs - bankCallbackNs`;
- demod service: `demodCompleteNs - demodStartNs`;
- decode queue residence: `decodeDequeueNs - decodeEnqueueNs`;
- decoder-to-line-observer interval: `lineCallbackNs - decodeStartNs`.

Timing collection is opt-in and follows the existing optical line-capture gate. The instrumentation adds no per-sample logging, heap allocation or blocking I/O to the existing receiver callback. Bank generation/sequence are retained even when timing is disabled; zero timestamps mean that boundary was not instrumented for that block. Android target-transition/presentation events remain separate and are not paired with a decoder row.

The deterministic capture-bridge test verifies metadata propagation and timestamp ordering. This validates transport of the trace, not the physical accuracy of the source-time estimate.

### 2. Calibrate the timestamp mapping — outstanding

The adapter field's semantics are verified as described above. The remaining task is to measure how `end5 - target5` maps to the host `steady_clock` callback timeline and to the actual IQ sample interval. The new trace quantifies host callback-to-enqueue and queue/service intervals, but callback entry is still the first host boundary: it cannot by itself reveal how long the USB transfer and adapter scheduling took before the callback. Correlate bank generation/sequence, sample count and callback timestamps against a controlled physical source or add a trustworthy adapter clock mapping; do not infer a transport constant from the field name or optical result.

Convert callback, queue, DSP/decode and row events into one monotonic clock domain with explicit units and documented origins. Where the adapter cannot provide a sample-acquisition timestamp, estimate callback-to-sample offset only from a measured/calibrated quantity, expose its uncertainty, and mark the optical result unavailable when the offset cannot be bounded tightly enough. Do not silently subtract an assumed USB latency.

### 3. Correct the measurement boundary

Keep the optical loopback metric explicitly defined as target physical transition to the decoder's first valid row derived from that source event. Do not label it camera-to-panel or capture-to-display latency.

Use source acquisition time for the source event. Use row completion time only for the separate decoder-row-completion metric. Add a separate display-presentation metric only if an actual presentation fence/photodiode boundary is available.

### 4. Full-frame completion defect — implemented separately

The independent opposite-parity content-validation defect is implemented in PR #195. That change requires the adjacent opposite-parity row to contain the expected post-transition image before accepting full-frame completion, and adds a deterministic stale-opposite-field regression. Its reported native CMake/CTest, ASan/UBSan, PAL/NTSC replay and Android tests passed on its recorded exact head. It does not fix or claim to fix the first-row timestamp-origin discrepancy. Keep #195 separately reviewable; do not duplicate its implementation in this investigation.

### 5. Validate against the same physical interval

Use the high-speed-camera reference with visible/recorded target transition and receiver output events. Define the first and last counted frames before collecting data. Run repeated trials and report median, sample count, spread/confidence and timestamp-calibration uncertainty. The app result and external reference must span identical boundaries.

## Acceptance criteria

- The meaning, units and clock origin of every timestamp in the path are documented.
- Measured callback/transport offset is quantified independently; no unverified constant is introduced.
- Instrumentation demonstrates whether the approximately 35.8 ms discrepancy is in source-time origin, queue residence, decoder processing or a mismatch in physical measurement boundaries.
- Unit tests cover trace metadata propagation and monotonic event ordering; calibrated source-time conversion remains outstanding until a trustworthy source-clock mapping exists. Full-frame opposite-parity content validation is covered by PR #195.
- Repeated hardware comparisons use identical optical boundaries and report uncertainty.
- No claim of corrected physical display latency is made from decoder timestamps alone.

## Relevant implementation

- `native/radio/radio.cpp`: `Radio::on_bank()`, callback timestamp and `t_sampled`.
- `native/dsp/video.cpp`: `Decoder::render_line()`, source-line estimate and row completion.
- `native/dsp/line_time.h`: tracked line-grid to source-time conversion and documented filter-delay convention.
- `native/radio/optical_measurement.cpp`: first-row and full-frame correlation/timing.
- `native/radio/optical_measurement.h`: measurement storage and metric interface.
- `third_party/wifi-sdr` at `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`: verified `BankMeta::end_us` contract.
- PR #195: implemented opposite-parity post-transition content validation.

## Diagnostic evidence

Four exports from `diagnostics/` on 16 December 2026:
- `latency-test_2026-12-16_19-22-41_optical-loopback.zip`
- `latency-test_2026-12-16_19-23-43_optical-loopback.zip`
- `latency-test_2026-12-16_19-26-32_optical-loopback.zip`
- `latency-test_2026-12-16_19-27-45_optical-loopback.zip`

All four report telemetry not included. The figures above are the values extracted from their `result.json` files.
