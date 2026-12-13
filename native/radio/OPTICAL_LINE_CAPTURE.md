# Optical decoded-line measurement bridge

This document describes the current bounded Android/JNI path for the LAT-001 optical loopback diagnostic. The implementation is connected end to end in software, but its result remains a **line-quantized optical-loopback estimate**, not a calibrated panel-scanout or glass-to-glass measurement.

## Capture and lifecycle

- Capture is disabled by default and enabled only while the opt-in diagnostic is open.
- The decoder's CompletedLine callback copies metadata and 32 horizontal luma-bin averages into a fixed 4096-record SPSC queue. It performs no JNI call, heap allocation, or wait.
- A dedicated Android HandlerThread serially drains batches (up to 2048 records per poll); JSON formatting and JNI allocation occur on that worker, not the UI or decoder thread.
- JNI feeds the same drained records into OpticalMeasurement, which joins the ROI observer to independent first-change and full-ROI correlators.
- The PRBS target records only actual state changes after Android's ViewTreeObserver.registerFrameCommitCallback.
- Stop, source loss, activity stop/destruction and radio close disable capture and abort the active measurement. The normal single-receiver display path is unchanged.

## Current ROI and metric semantics

The UI now performs a guided automatic ROI alignment before starting a measurement:

- The user aims the camera at the alternating black/white target and holds it steady during a separate 56-transition calibration sequence.
- The Android overlay accumulates per-cell minimum/maximum luma over decoded field-local rows and all 32 horizontal bins. Only identity-valid, sync-locked, non-holdover, pixel-valid, timestamped rows with known parity are considered.
- A cell is responsive only when at least two samples span 48 luma levels. The detector selects the largest contiguous responsive rectangle, trims one cell from its border to avoid edge blending, and requires at least 12 rows by 4 bins.
- The resulting field-local row and horizontal-bin bounds are passed into the native observer. No fixed row origin or hard-coded inset location is assumed.
- If no sufficiently large contiguous region is found, alignment fails visibly and the user can retry; the app does not fall back to guessed coordinates.
- During measurement, each field must still provide all distinct rows in the detected ROI with valid identity, sync, samples, timestamps and consistent known parity. Mixed/unknown parity, duplicates, stale/invalid rows and undecided luminance are rejected.

The two displayed measurements are deliberately named to avoid overstating their precision:

- **First changed row (line-quantized):** earliest source-line timestamp among accepted ROI rows showing the new target state. The 32 horizontal bins do not provide horizontal pixel timing, so this is not pixel-accurate first-pixel latency.
- **Full frame (two opposite-parity fields):** the later row-completion timestamp after two adjacent, complete fields with opposite parity both agree on the new target state. A missing/invalid field, sequence gap, source restart, parity mismatch, or state transition between fields breaks the pair. Pairs are non-overlapping, so each field contributes to at most one reconstructed frame observation. This is a field-quantized full-frame completion estimate; it is not pixel-accurate.

The PRBS run records 56 actual state transitions. The correlator searches a bounded delay window and rejects low-agreement or ambiguous peaks. Accepted repeated runs accumulate bounded per-metric samples and report median, MAD and a normal-equivalent 95% spread (2.96 × MAD). Agreement and peak margin are correlation-quality diagnostics, not calibrated statistical confidence intervals.

## Timestamp semantics

Decoder timestamps are native steady-clock estimates:

- sourceLineTimeS: tracked source-line origin estimate, not a measured hsync edge.
- rowCompletionTimeS: newest source-sample time used when the decoded row became available.

The target transition timestamp is sampled with Java System.nanoTime() in the HWUI frame-commit callback. Android's monotonic clock shares the CLOCK_MONOTONIC domain used by native steady_clock decoder timestamps. This is a frame-commit proxy: HWUI submission does not prove when the panel emitted the target pixels. The Choreographer frame/vsync timestamp is retained for diagnostics but is not substituted for scanout time.

Consequently, all reported values are labelled **optical loopback** and include uncertainty from display refresh/scanout, camera exposure/rolling shutter, analog transmission, receiver/demodulation, decoder line-time estimates and the frame-commit proxy. They must not be described as pure decoder latency or precise glass-to-glass latency.

## Remaining acceptance work

- Validate the automatic contrast-based ROI detector against physical cameras, aspect ratios, decoder standards, low-light scenes and picture-in-picture layouts. The current detector deliberately fails closed when it cannot find a sufficiently large responsive rectangle.
- Validate parity-aware two-field ROI reconstruction against PAL/NTSC captures and decoder field sequencing.
- Obtain a trustworthy app-window present-fence/panel presentation timestamp where supported, or explicitly characterize the frame-commit proxy's uncertainty on each device.
- Add broader Android UI/lifecycle tests for source loss, interruption, repeated runs and restoration, then run exact-head Android/native CI.
- Perform physical bench validation with the actual camera, display, receiver and decoder chain. Repeat runs and document accuracy and uncertainty. Synthetic tests do not establish physical measurement accuracy.

No third-party source or algorithm is reused in this measurement bridge.
