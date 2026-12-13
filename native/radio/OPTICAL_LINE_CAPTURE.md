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


## Current observer semantics (2026-12-13)

The active observer consumes every captured decoded line (the current queue is 1024 records, each with 32 horizontal luma bins; the older 1:16 / 256-row description above is stale). The picture_row coordinate is field-local and restarts for each field. field_parity must be known (0 or 1) and identical for every accepted row in a field; an unknown or mixed-parity field is rejected as a whole. A source/decoder generation change also invalidates the established target state.

The observer full_valid observation means the configured ROI was consistently covered within one field. It is not a reconstructed two-field frame. The correlator's legacy metric name full_frame must not be presented to users as a complete reconstructed frame until a parity-aware two-field assembler exists. Likewise, first_valid is earliest changed-row evidence from 32 horizontal luma bins, not a horizontal pixel timestamp; it is line-quantized and must be labelled accordingly. No physical latency accuracy is established by these software tests.
