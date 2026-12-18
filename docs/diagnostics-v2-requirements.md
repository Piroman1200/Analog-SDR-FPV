# Diagnostics v2 requirements

This specification defines the two explicit diagnostic capture modes: a complete five-second time window and a separate 24 MiB raw-payload budget with dynamic duration. Both retain synchronized comprehensive telemetry.

## Telemetry modes and separation

Fusion has two distinct telemetry surfaces. They must not share an always-on comprehensive instrumentation path.

### Live Fusion menu (normal operation)

The Fusion menu is an operational dashboard and must report only lightweight, actionable telemetry:

- Source quality A and source quality B.
- Actual A/B contribution or selected-share percentages.
- Percentage of time both sources are usable.
- Fusion quality gain relative to the best individual source.
- Clock correlation/lock state.
- Current clock skew and clock uncertainty.
- Registration validity and confidence.

Use short rolling aggregates (approximately one-second windows) and update the UI at approximately 2 Hz. Keep values stable and readable. Do not expose diagnostic counters, lifetime statistics, per-frame/per-line measurements, queue internals, pipeline stage timings or event histories in this menu.

### Comprehensive telemetry recording

When the user explicitly starts either diagnostic mode, save the comprehensive diagnostic dataset described below for exactly the same actual interval as the raw-input capture. The recording must include detailed temporal data, not only summary averages. The complete exported Android telemetry JSONL, including its mandatory final summary event, is bounded to 40 MiB UTF-8 per capture. The in-memory sample buffer reserves 64 KiB for that summary; the raw-input capture budget remains independently defined by the selected raw-input mode. Before JSON parsing, each sample's combined raw input is limited to the smaller of 256 KiB of characters and one-sixteenth of the remaining telemetry-byte budget. Oversized samples are rejected and counted, bounding transient parser/serialization allocations as well as the final JSONL size.

When comprehensive recording is inactive, its instrumentation must impose effectively zero processing overhead:

- Do not continuously collect or snapshot comprehensive diagnostic measurements.
- Do not run per-frame/per-line diagnostic instrumentation solely for a future recording.
- Do not allocate diagnostic buffers or perform diagnostic serialization while inactive.
- Do not add locks, waits, blocking synchronization or extra work to USB, DSP, decoder, fusion or rendering critical paths.
- Do not continuously calculate diagnostic-only averages, percentiles, maxima, timestamps or lifetime counters.
- Allocate/prepare bounded recording storage and enable detailed measurement only for the active recording interval; stop immediately when the interval ends.
- The ordinary live menu may continue to update its small set of lightweight operational metrics.

Recording may use bounded, allocation-free event writes to preallocated storage and asynchronous draining. It must not block video processing.

## Goals

A single diagnostic package must make it possible to distinguish decoder overload, queue starvation/overflow, fusion rejection and frame-output problems, while preserving enough original input data for deterministic offline replay.

## Comprehensive telemetry (highest priority first)

### 1. Per-stage processing time

Capture watch DSP/demod bank handling, decoder A, decoder B, per-line A/B handoff, fusion and frame-output assembly/sink independently. For each stage report sample count, average, worst case and approximate histogram P95 over the diagnostic interval, plus the last observed CPU core. Render submissions, swaps, failures and display latency are recorded separately. Use a monotonic clock. Instrumentation must be bounded, allocation-free on latency-critical paths, and must not introduce blocking locks. Keep DSP/demodulation separate from these stages rather than folding everything into a single decode-load value.

### 2. Queue state and drops

Record current/average/maximum queue depth, high-water marks and capacity for bank-to-DSP, DSP-to-decoder and fusion A/B row queues. Split decoder-queue drops by A and B. Include overflow, rejection, stale-generation, shutdown and other drop counters where available, with the reason distinguished rather than combined.

### 3. Frame, row and contribution accounting

Record input/output frame totals, row totals, fused/fallback/held/lost row totals, and actual A/B contribution totals. Include per-frame and per-line measurements where available.

### 4. Event timestamps and lifetime statistics

Record last-event timestamps for relevant state transitions, drops, overflows, rejections, clock updates and output events. Include relevant lifetime counters/statistics and their interval deltas. Keep event history bounded and report any telemetry-buffer overflow explicitly. The complete exported Android JSONL has a hard 40 MiB UTF-8 limit, including its final summary event. The sample buffer reserves 64 KiB for summary metadata, stops accepting additional samples at the first whole record that would exceed its remaining budget, and reports omitted samples in the manifest/summary.

### 5. CPU placement and thermal state

Record thread name, actual CPU/core observations and configured affinity where supported; per-core frequency; device temperature; and thermal-throttling status/severity. Mark unsupported or unavailable fields explicitly rather than substituting zero. Current implementation records the last observed CPU core per processing stage and samples per-core current frequencies, Android thermal severity and raw thermal-zone readings once per second where exposed by the OS; unsupported GPU metrics and unavailable thermal fields remain explicitly unavailable.

### 6. Build and runtime configuration

Include Git commit SHA, dirty/build identifier when available, app version, build type, and all processing settings that can affect output. At minimum include `strips`, `smooth_lines`, fusion/diversity mode, decoder settings, video standard, sample rate and relevant display/vsync settings. Preserve the exact effective values, not just UI labels.

### 7. Field and output event history

The timestamped 100 ms status samples preserve field/row rejection counters, last gap identity, frame-gate totals, queue drop counts and monotonic timestamps for queue drops/overflows. A dedicated per-field event log with every completion/abort transition is a follow-up enhancement, not a prerequisite for reviewing the current telemetry package.

### 8. Output-frame telemetry

Capture frame/field totals, render submissions, successful/failed swaps, last swap error and display timing. Per-line decoder and per-row fusion/output timings provide temporal detail without copying pixel buffers on the rendering critical path. Raw output pixel samples are intentionally excluded from this package.

## Raw input recording

The diagnostic package must contain the selected raw-input capture, not screenshots, decoded frames, or a lossy video encoding. The two selectable modes are: (1) exactly five seconds of full-rate input, with no payload cap; (2) exactly 24 MiB of raw payload, with duration determined by incoming throughput.

- Capture raw input only during the explicitly requested interval. Do not maintain an always-on raw-input ring buffer before or after that interval; doing so would impose continuous copy/buffer overhead while comprehensive recording is inactive. Start and stop capture with the same recording state that gates comprehensive telemetry.
- Preserve the original sample values and ordering for each available input path (A and B); do not normalize, resample, quantize again, or otherwise transform samples beyond the source's native capture representation.
- Include sample format, signedness, endianness, sample rate, centre frequency, tuning offset, source/path identity, sequence/generation and monotonic timestamps.
- If the source provides already-quantized integer IQ, write those exact integer samples. If the source API exposes floating-point samples only, document that representation and prove round-trip fidelity to the source values.
- Stage the selected raw capture in mode-sized, preallocated RAM; do not write raw data to disk during the capture interval. The five-second mode reserves the complete maximum-rate five-second buffer. The 24 MiB mode reserves only 24 MiB of payload plus bounded record-header overhead, never the five-second buffer. After the selected stop condition, the diagnostics worker dumps the completed buffer to a temporary file, atomically finalizes it, then streams it into the ZIP. Disk writes, compression, checksumming and finalization happen after capture and must not block USB, DSP, decoder, fusion or rendering workers.
- The five-second mode has no fixed raw-payload cap: for the current RTL8812BU format, the stream defines 8192 samples per 64 KiB bank (8 bytes per sample) and supports up to 40 MS/s, giving a 1.6 GB raw-payload upper bound over five seconds, plus 64-byte per-bank framing and a 32 MiB metadata margin. The 24 MiB mode has a hard raw-payload budget of exactly 24 × 1024 × 1024 bytes; stop before appending beyond it, preserve sample alignment, mark the final boundary in the record flags, and never describe an early/stalled or gap-containing capture as lossless. Its duration is dynamic and must be measured from monotonic timestamps. Preflight RAM and destination storage for the selected mode and reject before capture if the complete selected buffer cannot be reserved. The 24 MiB mode must not reserve the five-second buffer. A missing process-specific limit (RLIMIT_AS/cgroup) is not itself proof of zero available memory: use system MemAvailable as the conservative fallback, while honoring any finite process/cgroup limit that is exposed. Log measured VmSize, RLIMIT_AS, cgroup limit/usage, MemAvailable and the computed budget.
- Report actual start/end timestamps, duration, sample count, payload/framed byte counts, effective throughput, gaps, drops and stop reason. The 24 MiB mode stops exactly at its payload budget; if input stalls before reaching it, stop with an explicit incomplete/early-stop reason rather than waiting indefinitely. A capture with gaps or dropped blocks must not be labelled lossless.
- Derive timestamps for successive banks from the first adapter-derived timestamp plus receiver sequence, bank sample count and sample rate. Do not treat per-bank USB callback arrival jitter as an IQ sample discontinuity. Sequence holes and stream-generation changes remain explicit gaps and must keep the capture marked incomplete.
- Preserve enough metadata to replay both paths through the decoder/fusion pipeline offline. Prefer uncompressed storage; any lossless compression must be independently verifiable.

## Package format and integrity

Keep the existing JSON telemetry export compatible where practical. Add a versioned manifest describing every artifact, clock domain, units, capture interval, configuration, source format and completeness. Include checksums for raw recordings and frame samples. Missing/unsupported measurements must be represented as unavailable, never as fabricated zero values.

## Performance and safety constraints

- No artificial cap on the application's worker-thread count.
- No synchronous file I/O, unbounded allocations or contended global locks on real-time processing paths.
- Comprehensive diagnostic capture must be explicitly user-started, visibly identify the selected five-second or 24 MiB mode and actual duration, and be subject to mode-specific storage-space checks. Do not start it automatically from diagnostic events.
- A failed raw-IQ preflight must return a specific reason (receiver closed, insufficient memory, allocation failure or unsupported preflight) rather than a generic Boolean. The UI must report that reason; it must not imply that a working decoded video feed is required.
- When comprehensive recording is inactive, its instrumentation must be absent from the hot path or reduced to a branch with no diagnostic work.
- If capture cannot sustain the required input rate, report an incomplete capture rather than silently dropping data.

## Acceptance criteria

- The live Fusion menu contains only the lightweight operational metrics listed above and does not expose the comprehensive diagnostic dataset.
- Tests verify comprehensive instrumentation is inactive by default and does not collect detailed samples or allocate/serialize diagnostic data outside a recording.
- Tests verify enabling and stopping both the five-second and 24 MiB recording modes gates detailed instrumentation correctly, including exact budget completion and early input-stop handling.
- Tests verify exact five-second sample accounting and exact 24 MiB byte-budget termination, variable-rate dynamic duration, input-stall termination, no 1.6 GB reservation in the small mode, A/B path separation, no raw capture or ring-buffer maintenance while inactive, capture start/stop boundaries, clock monotonicity, and explicit gap/drop reporting.
- Tests verify stage timing aggregation, queue depth averages/high-water marks/capacity, split decoder drops, frame/row/contribution accounting and lifetime statistics. Dedicated per-field event history remains a follow-up enhancement.
- Tests verify manifest settings/build fingerprint and unavailable-field semantics.
- Tests verify render/frame counters and that diagnostic instrumentation is inactive outside the recording interval.
- Native tests, Android tests and SDFP v2 packed A/B replay through both decoders and the fusion runtime pass on the final PR head.
- After merge, hardware validation on the integrated `main` revision confirms sustained lossless capture at the maximum supported input rate without introducing measurable decoder/fusion latency or drops. This is post-merge acceptance, not a reason to hold an otherwise software-ready PR open.

## Scope note

Implementation status for this change: both native modes stage packed input in fully sized/touched RAM and perform the raw-file dump only after the selected stop condition. The five-second mode retains the complete maximum-rate buffer; the 24 MiB mode reserves only its exact payload budget plus bounded framing overhead and stops on that budget or an explicit input-stall condition. The diagnostics package records status, latency and render telemetry; gated decoder A/B block and per-line timings; fusion and frame-output timings; bank/decode/fusion queue depth averages, capacities, high-water marks and split drops; per-core frequency and thermal observations where available; and device/build/configuration metadata. Dedicated per-field event history remains a documented follow-up. Hardware validation remains post-merge acceptance and must be performed against the integrated `main` revision; it is not a pre-merge gate.
