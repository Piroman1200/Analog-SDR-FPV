# Cross-mode performance applicability audit

**Status:** source audit; no runtime changes  
**Baseline:** `main` at `89bce3862191be979d478c3c67c5f7b46598e3b1`  
**Related proposal:** [PR #212 — Fusion latency and CPU optimization proposal](https://github.com/Piroman1200/Analog-SDR-FPV/pull/212)

## Question

Which proposed Fusion latency/CPU/RAM optimizations also improve the existing analog receiver modes Off, Best and Combine?

## Conclusion

The row-pairing, registration, region-scoring and field-assembly optimizations are Fusion-only. They do not execute in Off, Best or Combine and should not be pushed into those paths.

The one clearly shared candidate is live SNR measurement: `Radio::measure_snr()` is called from the analog watch paths regardless of whether diversity is Off, Best, Combine or Fusion. It runs synchronously on the DSP worker. However, the current source review contains no stage timing showing that its FFT/PSD work is a material bottleneck. Moving it to another thread or changing its sampling policy without measurement would add copies, memory and scheduling complexity and could change reported SNR. Therefore this audit does not make that speculative runtime change.

The generic unpack path is also shared, but the existing implementation is a simple loop and there is no target-device evidence that it fails to auto-vectorize. An explicit SIMD rewrite is not justified until measured against the actual Android compiler/ABI and exact 12-bit unpack semantics.

## Applicability matrix

| Proposal item | Off | Best | Combine | Decision |
|---|---:|---:|---:|---|
| Completed-row Fusion worker kick | No | No | No | Fusion-only |
| Fusion drain re-arm / fresh `now_s` | No | No | No | Fusion-only |
| Fusion single-source fallback deadline | No | No | No | Fusion-only |
| Cached decoded-line luma plane | No | No | No | Fusion-only |
| Tracked inter-lane registration | No | No | No | Fusion-only |
| Fusion diagnostics gating | No | No | No | Fusion-only |
| Fusion assembler row-copy reduction | No | No | No | Fusion-only |
| Parallel A/B Fusion demodulation | No | No | No | Fusion topology only; high-risk |
| Adaptive lane-B suspension | No | No | No | Fusion-only; deferred |
| Move live SNR work off DSP thread | Yes | Yes | Yes | Shared candidate; profile first |
| SIMD/NEON `unpack_words()` | Yes | Yes | Yes | Shared candidate; verify compiler output and benchmark |
| Reduce `GainControl::look()` work | Yes | Yes | Yes | Already strided by `GainControl::kStride`; `BankPaths` preserves this when fetching packed words |
| Zero-copy bank handoff | Yes | Yes | Yes | Not approved: receiver callback buffer lifetime/API contract must be established first |

## Source evidence

### Live SNR is common to all analog diversity modes

- `native/radio/radio.cpp::handle_watch` selects Fusion or the legacy path.
- Fusion calls `measure_snr(_iq, ...)` directly.
- The legacy Off/Best/Combine path calls `watch_laid_out()`, which also calls `measure_snr(_iq, ...)`.
- `watch_from_words()` is selected only when SNR is not due, so Best/Combine still take the SNR path when a measurement is due.
- `measure_snr()` accumulates a 1024-point, 50%-overlap PSD over approximately 12 ms of IQ every 500 ms, then calculates carrier SNR before returning to the DSP loop.

This is the only explicit proposed optimization that directly touches a hot-path operation shared by Off, Best and Combine.

### Unpacking and gain look

- `unpack_words()` in `native/radio/radio.cpp` is used by both the legacy path and Fusion.
- `BankPaths` is the packed-word adapter used by the legacy Best/Combine fast path.
- `BankPaths::look_up_to()` samples gain at `GainControl::kStride`; it does not walk every IQ sample for gain statistics.
- `watch_from_words()` already avoids unpacking the unused seven-eighths of path B in Best and avoids materializing both full paths in the normal Combine path.

Do not regress this packed-word fast path by introducing unconditional full-path unpacking or extra staging buffers.

### Bank ownership

`Radio::on_bank()` copies the receiver callback's bytes into a pooled `std::vector<uint8_t>`. Removing that copy requires proof that wifi-sdr permits retaining or transferring ownership of the callback buffer. The current source inspection does not establish such a contract. Do not retain the callback pointer past its documented lifetime.

## Required profiling before a shared runtime optimization

Add temporary or diagnostics-gated stage timing (not always-on per-sample work) to isolate:

1. `unpack_words()` and `BankPaths::fetch()` cost.
2. `GainControl::look()` cost in both laid-out and packed-word paths.
3. `Psd::add()` cost separately from `Psd::db()` and `carrier_snr()`.
4. Time spent in `measure_snr()` versus the full `handle_watch()` bank duration.
5. DSP worker queue depth, bank age and dropped-bank count while SNR is due.

Measure on the same Android device, compiler/ABI, RF replay and build configuration for Off, Best and Combine. Report median and p95/p99 stage time, DSP worker utilization, queue high-water/overflow, SNR value stability and picture/decoder continuity. Include diagnostics-off runs to quantify instrumentation overhead.

## Acceptance constraints for a later shared optimization

- Off, Best and Combine must retain their current IQ source, gain-control input, SNR semantics and decoder output.
- Best must retain its packed-word path and must not unpack the unused portion of path B without a measured reason.
- Combine must retain path alignment, phase/weight tracking and stream-gap handling.
- Any asynchronous SNR worker must have bounded storage, explicit stream-generation/rate/shift identity, safe shutdown/restart, and a defined policy for a full queue. It must not publish an SNR value from an old carrier or sample rate.
- A strided SNR approximation is not equivalent to the current PSD and requires separate accuracy validation before use.
- Run deterministic IQ replay and native tests, then Android builds and sustained device tests. Do not claim a performance gain without before/after measurements.

## Scope of this PR

This is a documentation-only applicability audit. It intentionally does not alter Off, Best, Combine or Fusion runtime behaviour. The next implementation PR for shared code should be based on the measured bottleneck, not on a guessed optimization.
