# Optical decoded-line measurement bridge

This document describes the current bounded Android/JNI path for the LAT-001 optical loopback diagnostic. The implementation is connected end to end in software, but its result remains a **line-quantized optical-loopback estimate**, not a calibrated panel-scanout or glass-to-glass measurement.

## Capture and lifecycle

- Capture is disabled by default and enabled only while the opt-in diagnostic is open.
- The decoder's CompletedLine callback copies metadata and 32 horizontal luma-bin averages into a fixed 4096-record SPSC queue. It performs no JNI call, heap allocation, or wait.
- A dedicated Android HandlerThread serially drains batches (up to 2048 records per poll); JSON formatting and JNI allocation occur on that worker, not the UI or decoder thread.
- JNI feeds the same drained records into OpticalMeasurement, which stores the raster for contrast-only analysis.
- The PRBS target records only actual state changes. API 35+ uses a SurfaceFlinger transaction-completed present fence synchronized to the target View draw when supported; the HWUI frame-commit callback is the explicit fallback.
- Stop, source loss, activity stop/destruction and radio close disable capture and abort the active measurement. The normal single-receiver display path is unchanged.

## Analysis and metric semantics

There is no black/white threshold and no separate alignment run. At the end of a run:

- Blocks of 16 rows x 1 luma bin are correlated with the presented pattern at delays of 20-1000 ms (4 ms steps), after removing a moving mean (exposure drift). Offset and scale cancel, so raised black or dim or tinted white do not matter.
- The run is rejected unless the best delay has a match of at least 0.5 and beats every delay more than 60 ms away by 0.05. These limit match quality, not brightness, and are not yet tuned on hardware.
- Responsive blocks give one signal per row. A row has changed when it passes halfway between its levels just before and after a transition.
- **First changed row:** second-earliest row onset, line-quantized. **Full frame:** the time by which 90% of responsive rows have arrived in both parities (changed field plus the adjacent opposite-parity field), about one frame after first change (PAL 40 ms, NTSC 33 ms). Both metrics end at the decoder line timestamp; display of the received picture is not included. Each is the median over at least 16 transitions.

The PRBS run records 56 actual state transitions. Before starting, the user can select the standard rate (randomized 125–197 ms dwell, capped at 8 state changes/s) or slow rate (the same PRBS draw sequence with doubled dwell, capped at 4 state changes/s). The UI warns about flashing and photosensitivity; the rate selector is locked while a sequence is running. The correlator searches a bounded delay window and rejects low-agreement or ambiguous peaks. Accepted repeated runs accumulate bounded per-metric samples and report median, MAD and a normal-equivalent 95% spread (2.96 × MAD). Agreement and peak margin are correlation-quality diagnostics, not calibrated statistical confidence intervals.

## Timestamp semantics

Decoder timestamps are native steady-clock estimates:

- sourceLineTimeS: tracked source-line origin estimate, not a measured hsync edge.
- rowCompletionTimeS: newest source-sample time used when the decoded row became available.

When the explicit optical line-capture gate is enabled, each row also carries a bounded host-pipeline trace. Its `pipeline` object contains monotonic nanosecond timestamps for bank callback entry, bank enqueue, DSP dequeue, demodulation start/completion, decode-queue enqueue/dequeue, decoder start and completed-line callback entry. `bankSequence` and `bankGeneration` identify the bank whose discriminator block was being processed when this row callback was emitted. `bankSampleCount` and `sampleRateHz` preserve the block's size and rate; `adapterEndUs` exports the raw `BankMeta::end_us` value in microseconds; `bankSampleTimeEstimateNs` exports the exact callback-derived `t_sampled` estimate currently passed into the decoder. This is deliberately named the *emitting bank*: comb filtering can delay a row so that its source-line timestamp belongs to an earlier bank. `lineCallbackNs` marks entry to the receiver's completed-line observer, before quality-statistics work. `lineGridSample` preserves the decoder PLL's sample coordinate. Zero means a host stage was not instrumented (for example, the block was queued before capture was enabled).

These host timestamps share the native steady-clock domain with source-line estimates, but they do not turn `sourceLineTimeS` into a calibrated acquisition timestamp. Differences such as `dspDequeueNs - bankEnqueueNs` and `decodeDequeueNs - decodeEnqueueNs` quantify host queue residence; `demodCompleteNs - demodStartNs` and the interval from decode start to line callback quantify host processing. The exported `adapterEndUs` is a relative chip interval, not an absolute clock mapping. `bankSampleTimeEstimateNs` is the current callback-minus-`adapterEndUs` estimate used by the decoder, not a calibrated acquisition timestamp. These values can be compared with the host callback timestamp and bank sample count, but cannot alone reveal time spent in USB transport before callback entry. Android target-transition/presentation events remain a separate `presentations` array; they are not falsely paired with a decoder row or treated as panel-photon timestamps.

The target transition timestamp uses the SurfaceFlinger present fence on API 35+ when available. The overlay attaches a no-op SurfaceControl transaction to the next View-hierarchy draw with AttachedSurfaceControl.applyTransactionOnDraw(); the transaction-completed callback supplies a SyncFence, and SyncFence.getSignalTime() provides the presentation signal time in CLOCK_MONOTONIC. This is synchronized to the target View draw rather than merely timestamping application submission. It is still a compositor presentation fence, not a photodiode measurement of emitted panel light.

On older Android versions, or when the API 35 SurfaceControl transaction path is unavailable before a completion callback is registered, the app falls back to System.nanoTime() in the HWUI frame-commit callback. If the SurfaceControl completion callback does run but supplies an invalid present fence, the run fails closed; callback-dispatch time is never mislabeled as an HWUI commit timestamp. The Choreographer frame/vsync timestamp is retained for diagnostics. A run must use one timestamp source consistently: if a device changes between present-fence and commit-proxy timestamps mid-run, the native coordinator rejects that run rather than mixing their offsets.

Consequently, all reported values are labelled **optical loopback** and include uncertainty from display refresh/scanout and compositor-to-photon timing, camera exposure/rolling shutter, analog transmission, receiver/demodulation, and decoder line-time estimates. Fallback devices also include the HWUI commit-proxy uncertainty. They must not be described as pure decoder latency or precise glass-to-glass latency.

## Remaining acceptance work

- Tune the match limits and verify the responsive-block selection against physical cameras, reflections and low light.
- Validate parity-aware two-field ROI reconstruction against PAL/NTSC captures and decoder field sequencing.
- Characterize present-fence availability and compositor-to-photon uncertainty on supported devices; fallback devices remain explicitly labelled as HWUI commit-proxy measurements.
- Expand Android UI tests to cover repeated runs and complete display restoration; source-loss and background-abort regression tests now cover the corresponding cancellation paths.
- Perform physical bench validation with the actual camera, display, receiver and decoder chain. Repeat runs and document accuracy and uncertainty. Synthetic tests do not establish physical measurement accuracy.

No third-party source or algorithm is reused in this measurement bridge.
