# Optical latency discrepancy: suspected timestamp-origin error

## Status

Investigation proposal based on the 16 December 2026 diagnostic exports and the current `main` implementation. The leading cause below is a **testable hypothesis, not a confirmed root cause**. This change documents the evidence and the instrumentation/fix plan; it deliberately does not alter the live video path or publish a corrected latency number.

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

If the source timestamp is anchored to callback arrival without accounting for the USB transport/buffering interval, it can be later than the actual sampled video event. A late source timestamp directly inflates the measured transition-to-row interval. This is consistent with the direction of the observed discrepancy, but the available exports do not establish the size of that offset. A roughly 35.8 ms error would be needed to explain the observed difference and must be measured, not assumed.

A second possible contribution is queue residence time between bank callback, DSP/decode consumption and row callback. It must be measured separately from source-time origin: queue waiting should not be added to a source timestamp if that timestamp truly describes when the samples were acquired.

## Proposed solution

### 1. Instrument the timestamp chain without changing scheduling

Record monotonic timestamps and sample identity at these boundaries:

- bank callback entry (`steady_clock`);
- `BankMeta::end_us` and its documented clock/origin semantics;
- bank enqueue and DSP dequeue;
- decode enqueue and decoder consumption;
- discriminator block end;
- computed source-line time;
- row completion time;
- line-sink callback entry;
- renderer submission and Android presentation/fence completion, where available.

For every event, retain bank generation/sequence and sample-coordinate information so that queue residence and timestamp-origin error can be separated. Keep instrumentation bounded and opt-in; do not log per sample or introduce blocking I/O in the receiver callback.

### 2. Establish the timestamp contract

Document whether `BankMeta::end_us` means:
- elapsed adapter processing time;
- time since acquisition of the last sample;
- USB transfer duration;
- or another interval.

Do not infer its meaning from the field name. Verify the adapter implementation and measure its error against a controlled source. Convert all event timestamps into one monotonic clock domain with explicit units and documented origins.

Where the adapter cannot provide a sample-acquisition timestamp, estimate the callback-to-sample offset only from a measured/calibrated quantity, expose its uncertainty, and mark the optical result unavailable when the offset cannot be bounded tightly enough. Do not silently subtract an assumed USB latency.

### 3. Correct the measurement boundary

Keep the optical loopback metric explicitly defined as target physical transition to the decoder's first valid row derived from that source event. Do not label it camera-to-panel or capture-to-display latency.

Use source acquisition time for the source event. Use row completion time only for the separate decoder-row-completion metric. Add a separate display-presentation metric only if an actual presentation fence/photodiode boundary is available.

### 4. Tighten full-frame completion validation

The current full-frame path looks for an adjacent opposite-parity row and uses its `_end` timestamp after detecting a transition in the first field. Before accepting that completion, also verify that the opposite-parity row itself contains the expected post-transition state. Add deterministic tests for:
- opposite parity present but still showing the pre-transition state;
- missing/duplicated parity;
- non-adjacent fields;
- rows completing in different orders;
- PAL and NTSC cadence.

This is a separate correctness issue from the first-row timestamp-origin hypothesis.

### 5. Validate against the same physical interval

Use the high-speed-camera reference with visible/recorded target transition and receiver output events. Define the first and last counted frames before collecting data. Run repeated trials and report median, sample count, spread/confidence and timestamp-calibration uncertainty. The app result and external reference must span identical boundaries.

## Acceptance criteria

- The meaning, units and clock origin of every timestamp in the path are documented.
- Measured callback/transport offset is quantified independently; no unverified constant is introduced.
- Instrumentation demonstrates whether the approximately 35.8 ms discrepancy is in source-time origin, queue residence, decoder processing or a mismatch in physical measurement boundaries.
- Unit tests cover timestamp conversion and full-frame opposite-parity content validation.
- Repeated hardware comparisons use identical optical boundaries and report uncertainty.
- No claim of corrected physical display latency is made from decoder timestamps alone.

## Relevant implementation

- `native/radio/radio.cpp`: `Radio::on_bank()`, callback timestamp and `t_sampled`.
- `native/dsp/video.cpp`: `Decoder::render_line()`, source-line estimate and row completion.
- `native/dsp/line_time.h`: tracked line-grid to source-time conversion and documented filter-delay convention.
- `native/radio/optical_measurement.cpp`: first-row and full-frame correlation/timing.
- `native/radio/optical_measurement.h`: measurement storage and metric interface.

## Diagnostic evidence

Four exports from `diagnostics/` on 16 December 2026:
- `latency-test_2026-12-16_19-22-41_optical-loopback.zip`
- `latency-test_2026-12-16_19-23-43_optical-loopback.zip`
- `latency-test_2026-12-16_19-26-32_optical-loopback.zip`
- `latency-test_2026-12-16_19-27-45_optical-loopback.zip`

All four report telemetry not included. The figures above are the values extracted from their `result.json` files.
