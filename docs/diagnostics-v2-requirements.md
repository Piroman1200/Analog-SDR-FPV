# Diagnostics v2 requirements

This specification extends the merged bounded telemetry export from PR #171. It does not replace the existing ten-second status-history capture.

## Goals

A single diagnostic package must make it possible to distinguish decoder overload, queue starvation/overflow, fusion rejection and frame-output problems, while preserving enough original input data for deterministic offline replay.

## Telemetry (highest priority first)

### 1. Per-stage processing time

Capture decoder A, decoder B, fusion and frame-output durations independently. For each stage report sample count, average, worst case and P95 over the diagnostic interval. Use a monotonic clock. Instrumentation must be bounded, allocation-free on latency-critical paths, and must not introduce blocking locks. Keep DSP/demodulation separate from these stages rather than folding everything into a single decode-load value.

### 2. Queue state and drops

Record current/average/maximum queue depth and capacity for relevant queues. Split dropped input blocks by decoder A and decoder B, and distinguish overflow from stale-generation or shutdown rejection where available.

### 3. CPU placement and thermal state

Record thread name, actual CPU/core observations and configured affinity where supported; per-core frequency; device temperature; and thermal-throttling status/severity. Mark unsupported or unavailable fields explicitly rather than substituting zero.

### 4. Build and runtime configuration

Include Git commit SHA, dirty/build identifier when available, app version, build type, and all processing settings that can affect output. At minimum include `strips`, `smooth_lines`, fusion/diversity mode, decoder settings, video standard, sample rate and relevant display/vsync settings. Preserve the exact effective values, not just UI labels.

### 5. Field event history

For each aborted/rejected/incomplete field, record monotonic timestamp, field sequence/generation, reason, row index and source (A, B or fused). Include corresponding completion/acceptance events where useful. Keep the event log bounded and make overflow explicit. Correlate events with stage and queue metrics using the same clock domain.

### 6. Output frame samples

Capture a small configurable number of consecutive output frames/fields (default at least five) with sequence IDs and monotonic timestamps. Capture must not block or copy synchronously on the rendering critical path. Clearly label whether samples are pre- or post-frame-gate and whether they are decoded fields or presented frames.

## Raw input recording

The diagnostic package must contain **10 seconds of lossless raw input**, not screenshots, decoded frames, or a lossy video encoding.

- Retain the most recent ten seconds in a bounded ring buffer and freeze it on manual trigger or diagnostic-event trigger.
- Preserve the original sample values and ordering for each available input path (A and B); do not normalize, resample, quantize again, or otherwise transform samples beyond the source's native capture representation.
- Include sample format, signedness, endianness, sample rate, centre frequency, tuning offset, source/path identity, sequence/generation and monotonic timestamps.
- If the source provides already-quantized integer IQ, write those exact integer samples. If the source API exposes floating-point samples only, document that representation and prove round-trip fidelity to the source values.
- Use asynchronous buffered disk I/O. Disk writes, compression (if any), and file finalization must not block USB, DSP, decoder, fusion or rendering workers.
- Report actual duration, sample count, byte count, gaps, and any dropped capture blocks. A capture with gaps must not be labelled lossless.
- Preserve enough metadata to replay both paths through the decoder/fusion pipeline offline. Prefer uncompressed storage; any lossless compression must be independently verifiable.

## Package format and integrity

Keep the existing JSON telemetry export compatible where practical. Add a versioned manifest describing every artifact, clock domain, units, capture interval, configuration, source format and completeness. Include checksums for raw recordings and frame samples. Missing/unsupported measurements must be represented as unavailable, never as fabricated zero values.

## Performance and safety constraints

- No artificial cap on the application's worker-thread count.
- No synchronous file I/O, unbounded allocations or contended global locks on real-time processing paths.
- Diagnostic capture must be opt-in or event-triggered with explicit user-visible state and storage-space checks.
- If capture cannot sustain the required input rate, report an incomplete capture rather than silently dropping data.

## Acceptance criteria

- Tests verify exact ten-second sample accounting, A/B path separation, ring-buffer wraparound, trigger freeze, clock monotonicity, and explicit gap/drop reporting.
- Tests verify stage timing aggregation and field-event correlation.
- Tests verify manifest settings/build fingerprint and unavailable-field semantics.
- Tests verify frame capture ordering and that capture does not block the render path.
- Native tests, Android tests and replay validation pass on the final PR head.
- Hardware validation confirms sustained lossless capture at the maximum supported input rate without introducing measurable decoder/fusion latency or drops.

## Scope note

This is a requirements/specification PR. It deliberately does not claim that diagnostics v2 or the ten-second lossless ring buffer has been implemented.