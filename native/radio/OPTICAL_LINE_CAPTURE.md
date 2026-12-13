# Optical decoded-line capture bridge

This is the bounded Android-facing input bridge for the optical loopback diagnostic. It does **not** calculate or report latency by itself.

## Lifecycle

- Capture is disabled by default.
- Android calls `Engine.setOpticalCapture(true)` only while the diagnostic is active.
- The decoder checks an atomic enable flag before doing line-observation work. Normal viewing therefore does not calculate line timestamps or luma bins for this diagnostic.
- Android polls `Engine.opticalLines(maxRows)`; JSON formatting and JNI allocation happen on the polling thread, never in the decoder callback.
- Disable capture on stop, source loss, activity teardown or radio close.

## Bounded data path

The decoder callback is a single producer. JNI polling is the single consumer. A fixed 256-row SPSC queue copies a compact record and never waits. To keep the UI polling path bounded, the producer records one in every sixteen decoder lines; intentional decimation is not counted as a drop. When the queue is full or a sampled row is invalid, it drops that row and increments `dropped`; it never overwrites unread data or blocks decoding.

Each record contains (at a 1:16 line sampling stride):

- Input-stream and decoder-instance generations, field sequence, decoder line index, picture row and field parity.
- PAL/NTSC indication and validity flags (identity, hsync lock, holdover, pixel samples, source-line time and row-completion time).
- Sixteen horizontal average-luminance bins sampled from the decoded RGBX row.

The bins preserve enough spatial information for Android-side target-region guidance and coarse patch classification without copying a full decoded frame or line.

## Timestamp semantics and limitations

Both timestamps are estimates in the native steady-clock domain:

- `sourceLineTimeS`: tracked source-line origin estimate, not a measured hsync edge.
- `rowCompletionTimeS`: newest source-sample time used when the decoded row became available.

They are distinct and must not be interchanged. A missing timestamp is encoded as zero and its validity bit is clear. Decoder generations must be checked before combining records across restarts.

The integer `flags` bitfield is: bit 0 PAL; bit 1 runtime identity valid; bit 2 hsync locked; bit 3 holdover; bit 4 all output pixels have source samples; bit 5 source-line timestamp valid; bit 6 row-completion timestamp valid.

Sixteen bins are not pixel-resolved observations. They cannot establish pixel-accurate first-pixel latency, and a row timestamp cannot by itself prove full-frame ROI completion. Android must still align/validate the target region, establish the display's actual presentation timestamp for each emitted transition, and explicitly report frame/line quantization and uncertainty. Until those paths are connected and physically validated, this bridge is telemetry only and must not produce a latency result.

## Android target frame-commit timestamps

The optical overlay now changes target state from a `Choreographer` frame callback and registers a
`ViewTreeObserver.registerFrameCommitCallback` for that frame. The callback fires after HWUI has
committed the target frame. The callback samples Java `System.nanoTime()` immediately and passes it through JNI as
`commitTimeNs`; Android's monotonic clock shares the `CLOCK_MONOTONIC` domain used by native
`steady_clock` decoder timestamps. The accompanying `frameTimeNs` is Android's Choreographer
frame/vsync timestamp.

These are **frame-commit timestamps, not physical display-present/scanout timestamps**. HWUI's commit
means the frame was submitted by the hardware renderer; it does not prove when the panel emitted the
target pixels. The callback is only available for the hardware-accelerated view path (the app's normal
window). No latency correlator may treat this timestamp as photon time without adding the display
scanout/refresh uncertainty. The native bridge retains up to 128 events and counts overflow; polling
drains them alongside decoder telemetry. Capture is reset/enabled only for the diagnostic.

This is a usable monotonic presentation-boundary proxy for subsequent integration, but devices that
need true display-present timing still require a platform API exposing actual present-fence/present
timestamps for the app window surface. The EGL frame-timestamp extension currently used by the native
video SurfaceView measures a different surface and cannot be substituted for the overlay's target.

## Native measurement pipeline (LAT-001 / #78)

`Native.opticalPump(maxRows)` replaces per-row JSON on the UI thread. The poll thread pops up to `maxRows` decoder
lines and all pending frame commits, feeds `render/optical_measurement.h` (`OpticalMeasurement`) and receives a
fixed-size status JSON (ROI, coverage, run counts, median/MAD). `Native.opticalLines` remains for raw diagnostics.

Stages, all with fixed storage after construction:

1. **Calibrating** - `OpticalRoiCalibrator` classifies every (picture row x luma bin) cell per valid line. A cell
   follows the target when it repeatedly shows both extremes and rarely mid-grey; the largest all-active rectangle
   (shrunk by a small edge margin) is the ROI. This is the ROI selection and the camera-to-picture alignment. It
   waits for the target sequence (>= 6 presented transitions, >= 100 fields) and fails with `no_roi` after 1500
   fields of target activity without a region.
2. **Verifying** - `OpticalRoiCoverage` counts distinct valid ROI rows per decoder field over 40 fields. The 20th
   percentile becomes the observer's `min_rows` (measured, not assumed from interlace layout). Below 4 rows ->
   `low_coverage`.
3. **Measuring** - `OpticalRoiObserver` -> `OpticalLatencySession`, runs of 400 field observations (or 12 s), at
   least 20 completed runs requested (max 40 attempted). Each run is anchored with the last presented transition.

A source/decoder generation change discards the run in progress, counts it, and restarts calibration; completed runs
are kept. Presentation times are HWUI frame-commit times (proxy for scanout); the status says so.
