# Fusion latency, CPU and memory optimization proposal

**Status:** proposal only — no runtime code changed  
**Baseline:** `main` at `89bce3862191be979d478c3c67c5f7b46598e3b1` (2026-12-17)  
**Scope:** Android analog antenna-diversity Fusion runtime; preserve the existing Off/Best/Combine paths and single-receiver behaviour.

## Purpose

This document turns the fusion-path review into a staged, measurable engineering plan. The review was a source inspection, not a build, profile or hardware measurement. All expected gains below are hypotheses until confirmed on the target Android device and with deterministic replay.

The implementation already has bounded per-lane completed-line queues, calibrated timestamp pairing, registration/quality selection, fallback and a field assembler. The next work should optimize the live path without weakening its timestamp, generation, row-identity, bounded-memory or fallback guarantees.

## Goals and non-goals

### Goals

- Reduce completed-row-to-fused-output latency and avoid block-boundary wake-up delays.
- Prevent queue backlog and stale-time decisions when the worker is busy.
- Reduce repeated RGBX-to-luma work and registration search cost.
- Reduce avoidable row copies and memory bandwidth.
- Measure each change against a repeatable baseline, including CPU, queue depth, overflow and image correctness.

### Non-goals for this proposal

- No changes to the legacy Off/Best/Combine paths.
- No changes to decoder PLL timing or cross-lane clock calibration semantics.
- No unbounded queues, blocking decoder callbacks or speculative row publication.
- No adaptive suspension of lane B in the first optimization series.
- No claim of RF-to-display latency improvement based only on callback timestamps.
- No implementation or performance claim in this documentation-only proposal.

## Priority 0 — establish a trustworthy baseline

Before changing the hot path, capture the existing diagnostics and add only missing measurements needed to attribute cost.

Record at minimum:

- `_diagnostic_fusion`, `_diagnostic_decoder_a`, `_diagnostic_decoder_b`.
- A/B queue capacity, current depth and high-water mark, overflow count and last-overflow time.
- Time from callback arrival to worker dequeue, pair-ready to output, and total callback-arrival-to-output. Keep source-clock timestamps separate from host steady-clock timestamps.
- Rows per worker wake, maximum drain batch, drain-loop duration and worker idle/wait duration.
- Registration search candidates and elapsed time; quality-score elapsed time; luma conversion count/time.
- Fused/fallback/no-output totals, rejection reasons, pair skew, clock uncertainty, registration confidence and frame/field continuity.
- CPU time and sustained device temperature during a fixed replay.

Use identical A/B IQ replay inputs, decoder settings, device, build type and test duration for before/after comparisons. Include clean signal, asymmetric fades, lane loss/recovery, timestamp drift/jitter, queue pressure, PAL/NTSC and stream-generation changes. Preserve raw per-run results; do not report only averages.

**Gate:** do not accept an optimization that reduces CPU while increasing row loss, stale output, field discontinuities, fallback delay or image defects.

## Priority 1 — small, local worker scheduling and correctness fixes

### 1.1 Wake the fusion worker at completed-row granularity

**Hypothesis:** rows are copied into the SPSC queues from decoder callbacks, but the worker is kicked only after a decoder block returns. This can add up to one block's remaining decode time to an otherwise-ready pair.

**Proposal:**

- Add a non-blocking `fusion_kick()` from the completed-row callback after successful queue insertion.
- Implement the kick as a coalescing atomic pending flag plus condition-variable notification (or an equivalent existing wake primitive).
- Never take a contended mutex, perform pairing, score pixels, assemble strips or call the output sink in the decoder callback.
- Ensure the consumer clears/rechecks the pending state without a lost-wakeup race.
- Retain a bounded timeout/deadline wake for single-source fallback and shutdown.

**Tests:** row callback wakes a sleeping worker; coalesced notifications still drain all queued rows; simultaneous A/B pushes do not lose a wake; shutdown and queue-empty transitions do not deadlock; callback work remains bounded.

### 1.2 Drain beyond the fixed batch limit and refresh time per decision

**Hypothesis:** a fixed maximum number of rows per worker wake can leave queued work dormant until another block completes. A single `now_s` snapshot reused across a long drain can also make freshness/future checks stale.

**Proposal:**

- Keep a bounded per-wake work budget to protect scheduling fairness.
- When the budget is reached and work remains, immediately re-arm/yield and continue; do not sleep waiting for an unrelated future block.
- Obtain a fresh host steady-clock value for each age/freshness decision (or pass a monotonic timestamp sampled immediately before each decision).
- Preserve the distinction between host arrival time and calibrated receiver source/completion times.
- Ensure all exit paths, including no pair available, generation change, fallback and shutdown, leave the wake state consistent.

**Tests:** more than one batch of pairs is drained without a new decoder block; worker preemption does not incorrectly classify a newly arrived row as future/stale; bounded fairness under continuous load; no busy-spin when queues are empty.

### 1.3 Use deadline-based fallback waiting

**Hypothesis:** a millisecond-granularity queue wait can overshoot the configured single-source fallback deadline.

**Proposal:** wait until the earliest relevant deadline (oldest eligible row arrival plus fallback delay), using a monotonic clock and microsecond-capable wait where supported. Recompute the deadline after every wake, queue change and clock adjustment. Keep fallback deterministic and bounded.

**Tests:** fallback fires within a documented scheduler tolerance; earlier A/B arrivals reset/re-evaluate the deadline correctly; spurious wakes do not cause early output; stop/restart cancels waits safely.

## Priority 2 — reduce per-row CPU cost

### 2.1 Cache luma once per completed row

**Hypothesis:** multiple fusion stages independently derive luma from the same RGBX pixels, causing repeated arithmetic in registration, region scoring and live clock correlation.

**Proposal:**

- Introduce a compact luma plane associated with each queued row, computed once from the source pixels.
- Prefer decoder-provided Y/luma if it is already available with matching lifetime and pixel semantics; otherwise compute a single scalar reference implementation first.
- Make the plane ownership explicit and bounded with the queue slot; do not retain borrowed decoder buffers.
- Convert registration, rail/gradient/curvature scoring and clock correlation to consume the cached plane.
- Add an optimized NEON implementation only after bit-exact or explicitly tolerance-bounded equivalence tests against the scalar implementation.

**Memory trade-off:** an additional 720-byte luma plane per queue slot (subject to actual width/capacity and alignment). Confirm total queue footprint before implementation. Consider computing only the active width and avoid dynamic allocation in the callback.

**Tests:** scalar/optimized luma equivalence across pixel formats and edge values; identical registration and quality decisions on deterministic fixtures; queue wraparound and row reuse do not expose stale luma.

### 2.2 Track registration displacement

**Hypothesis:** the inter-lane horizontal displacement is usually locally stable, so a full search over the complete shift range on every row may be redundant.

**Proposal:**

- Retain the last accepted displacement and search a narrow neighbourhood around it on ordinary rows.
- Run the full search periodically and immediately when confidence/error degrades, the narrow search fails, or a discontinuity/reacquisition occurs.
- Bound the maximum interval between full searches; make it a named, testable policy rather than an implicit constant.
- Reset tracking on stream generation, field/standard changes and registration invalidation.
- Never accept a narrow-search result solely because it is the best available candidate; preserve current confidence and validity thresholds.

**Tests:** stable shift, slow drift, abrupt shift, occlusion/fade, wrong local minimum, periodic full-search recovery and reset boundaries. Compare quality/error and selected-source maps against exhaustive search.

### 2.3 Remove unconditional diagnostics work from the hot path

Audit `record_contribution`, `record_quality` and per-row diagnostic flag updates. Gate expensive aggregation when diagnostics are disabled, while keeping correctness-critical counters and low-cost health state intact. Avoid changing diagnostics semantics silently.

**Tests:** diagnostics on/off produce identical fused pixels and decisions; counters remain correct when enabled; no data races when diagnostics are toggled during lifecycle transitions.

## Priority 3 — reduce memory traffic and copies

### 3.1 Fuse directly into assembler-owned output storage

**Hypothesis:** the current path may copy a full row through staging, output, remembered-output and assembler buffers.

**Proposal:**

- Trace ownership and lifetime of every row buffer end-to-end before editing.
- Where safe, let the selector write directly into the assembler's destination row.
- Preserve the A-margin/edge handling and previous-row hold behaviour without a redundant full-row snapshot.
- Remove remembered output storage only if the assembler can provide the exact previous valid row with the same generation/field semantics.
- Keep overlap-safe behaviour for any public span-based selector API; do not remove its overlap protections without replacing them with a proven contract.

**Tests:** byte-identical output for existing fixtures; held-row behaviour; partial strips; smooth-line interpolation; generation/field transitions; overlapping spans; no use-after-release of queue slots.

### 3.2 Bound queue memory from measured service time

Do not change queue capacities based on guessed bank sizes. Use observed queue high-water marks, burst duration, overflow rate and worst-case service time under thermal throttling. Select a capacity that absorbs measured short bursts while keeping worst-case queued age within the latency budget. Keep overflow explicit and observable; do not silently overwrite old rows.

## Priority 4 — structural scheduling changes (separate follow-up)

### 4.1 Parallelize A/B demodulation only if profiling proves it is a bottleneck

The current runtime design documentation describes A and B demodulation on the DSP thread followed by decode work on the decode worker. Moving demodulation to separate lane workers could reduce systematic B lag and DSP serialization, but it changes buffer ownership, scheduling, ordering and lifecycle.

Before implementation:

- Inspect the actual `DemodBlock`, `FrontEnd`, `Bank` and `kBankSamples` ownership/lifetime contracts.
- Measure unpack, gain lookup, SNR measurement, repair/bank recording and demodulation separately.
- Prove each lane has an independent bounded IQ buffer and that no URB/bank storage is reused before both consumers finish.
- Preserve discontinuity propagation and per-lane ordering across retune, rate changes, USB gaps and shutdown.
- Compare two worker scheduling policies under CPU contention and thermal throttling.

Do not move work merely to a new thread if copies, context switches or contention increase total latency.

### 4.2 Move periodic SNR measurement off the critical DSP path only if justified

Measure the actual cost and cadence of `measure_snr`. If it creates material stalls, consider a low-priority worker or a strided sample subset. Validate that reported SNR remains representative and that it cannot read recycled bank buffers.

## Deferred / high-risk idea — adaptive lane-B suspension

The quality estimator may indicate that B contributes little during stable high-SNR periods. Suspending B could save substantial CPU, but it risks losing diversity exactly when a fast fade begins and requires a reliable wake/re-lock strategy.

Do not include this in the first optimization series. First establish:
- a measurable contribution/gain threshold with hysteresis and a minimum observation interval;
- a fade trigger that resumes B before the A-only path degrades materially;
- bounded B PLL/decoder reacquisition time under realistic fades;
- proof that no stale B rows can re-enter pairing after resume;
- A-only versus adaptive-B quality and latency comparisons across repeatable RF captures.

It should be a separately reviewed experiment, disabled from the production path until those criteria pass.

## RAM and acquisition-path investigations

These are audit items, not approved changes:

- Inspect the actual `_qcap`, decoder queue capacities and `kBankSamples` definitions before estimating memory.
- Trace `complex<float>` unpack buffers and determine whether int16 IQ or direct word-based demodulation is feasible without changing numerical behaviour.
- Inspect diagnostic capture allocation and lifetime. If a large capture reservation is confirmed, evaluate a bounded/file-backed ring without changing capture semantics.
- Inspect `on_bank` ownership and the wifi-sdr URB API before considering zero-copy bank handoff. Never retain a driver buffer past its documented lifetime.
- Measure peak resident memory and memory bandwidth on device; host-only allocation estimates are insufficient.

## Proposed implementation sequence

| Order | Change | Risk | Required evidence before merge |
|---|---|---|---|
| 0 | Baseline instrumentation and replay runs | Low | Reproducible per-stage timing and queue/quality baseline |
| 1 | Callback-granularity kick | Medium | No lost wakeups, bounded callback, lower row wait |
| 2 | Re-arm drain budget + fresh time sampling | Medium | No stranded rows, no false age/future drops |
| 3 | Deadline-based fallback wait | Medium | Fallback deadline accuracy and lifecycle tests |
| 4 | Cached luma plane | Medium | Equivalent decisions/pixels, lower CPU, bounded memory |
| 5 | Tracked registration with periodic full search | Medium-high | Recovery tests and no quality regression |
| 6 | Diagnostics gating | Low-medium | Identical output with diagnostics on/off |
| 7 | Copy reduction | High | Exact output and lifetime/overlap safety |
| 8 | Parallel demodulation / SNR relocation | High | Profiled bottleneck and end-to-end replay benefit |
| 9 | Adaptive B experiment | Very high | Fade detection/reacquisition and RF replay evidence |

Keep each implementation stage in a focused PR. Do not combine structural threading, adaptive lane suspension and pixel-buffer ownership changes into the first optimization PR.

## Acceptance criteria

A change is eligible for merge only when:

1. Native tests cover normal operation, queue overflow, queue wraparound, generation restart, field/standard transitions, one-lane loss/recovery and shutdown/reopen.
2. Deterministic A/B IQ replay demonstrates no regression in fused output, fallback correctness, row continuity or image quality.
3. The exact PR head passes relevant native Release, ASan/UBSan and Android CI checks required by the repository.
4. Before/after measurements use the same device/input/build and report median plus tail latency (at least p95/p99), CPU time, queue high-water/overflow and peak memory.
5. The report distinguishes software replay from physical RTL8812BU/RF validation. Hardware path-skew and sustained thermal tests remain separate acceptance evidence.
6. Existing single-receiver and Off/Best/Combine behaviour remains unchanged.

## Relevant implementation areas

Current source layout on the baseline:

- `native/dsp/fusion_line_pairer.h` — bounded row queues and pairing/freshness policy.
- `native/dsp/fusion_line_pipeline.cpp` — registration, scoring and region selection.
- `native/dsp/fusion_quality.cpp` — row/region quality calculations.
- `native/dsp/fusion_live_clock_lock.cpp` — relative live clock estimation/correlation.
- `native/dsp/fusion_line_runtime.cpp` — runtime processing and fallback.
- `native/dsp/fusion_frame_assembler.h` — field/strip assembly and row lifetime boundary.
- `native/dsp/fusion.cpp` — fusion orchestration and diagnostics.
- `native/radio/radio.cpp` — DSP/decode/fusion worker scheduling and bank flow.
- `native/dsp/video.cpp` — `FrontEnd` and decoder callback integration; inspect before proposing demodulation ownership changes.
- `native/tests/` — deterministic fusion, replay, assembler, quality and lifecycle tests.

## Review caveat

The originating review explicitly did not build or profile the code and did not inspect `FrontEnd`, `kBankSamples`, `_qcap` or queue capacities. Therefore all estimated throughput, memory and expected speedup figures are intentionally omitted here until measured. Validate every suspected bottleneck against current `main` and diagnostics before implementing it.
