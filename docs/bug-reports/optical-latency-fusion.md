## Optical latency: final-output capture and timestamp accounting

### Observed behaviour

- Optical measurement was unavailable in Fusion because capture observed the A decoder rather than the assembled output raster.
- The UI's accepted-run count was easy to mistake for a received-frame count.
- Reported latency differed from independent optical measurements; source-sample timestamps and final receiver-output timing were not clearly separated.

### Required behaviour

1. Capture each available final selected-mode output frame/field and every unique row delivered in strips.
2. Use the same final `FrameSink` for Off, Best, Combine and Fusion; Fusion capture must occur after field assembly and `FrameGate`.
3. Preserve actual output field sequence, parity and stream/decoder generations. Do not infer parity by toggling when fields can be dropped; during a mid-field A/B switch, keep the parity from the first strip of that output field.
4. Keep target presentation timestamps, source sample timestamps and receiver output timestamps as separate values.
5. Count completed output frames, target transitions recorded/rejected, valid first-change observations, valid full-frame observations and accepted runs independently.
6. Classify rejected observations by reason and expose those counts in the result.

### Implemented

- `Frame` now carries output field identity from the normal decoder and Fusion assembler.
- The JNI `FrameSink` captures the final selected-mode raster. Each strip contributes only new field rows to a bounded queue.
- Receiver output timestamps are taken at the final selected-mode callback; source timestamps remain separate optional metadata when available. Target presentation timestamps continue to come from the selected display presentation provider.
- The measurement correlates against receiver output timestamps, not the earlier RF sample timestamp.
- The UI reports output frames, target transitions, valid first/full observations, accepted runs and reason-coded rejections separately.
- Live telemetry now keys resets from the actual JNI `outputGeneration` field (the previous UI read a nonexistent `decoderGeneration` key), and distinguishes completed output fields, rejected fields, receiver timestamps, optional source/completion timestamps and capture-queue drops. The metric label explicitly says `accepted measurement runs`, not frames.
- Regression tests cover final-output strip capture, Fusion availability, actual field identity, independent source/receiver clocks, and real NTSC + PAL decoder-to-capture integration with strip output enabled (checking every completed field and row).

### Measurement boundaries — three different events

The result contains distinct timing paths. They must not be added together or presented as interchangeable measurements.

1. **Optical loopback (the primary optical result):** the target overlay's presentation timestamp (SurfaceFlinger present fence on supported devices, otherwise an explicitly labelled HWUI frame-commit proxy) to the receiver's final selected-mode `FrameSink` callback. The receiver timestamp is taken immediately after the native `FrameSink` invokes `g_screen->post(f)` and the renderer-input handoff returns. This measures the target-to-receiver pipeline, including the camera/video path and receiver processing up to native raster delivery.
2. **Receiver output → tablet renderer/display (separate diagnostic):** `Screen::latency` correlates the incoming raster's top/bottom row arrival with the renderer's EGL submission/swap and, where available, display frame-timing feedback. Otherwise it reports an expected-present estimate. This is a concurrent renderer/display diagnostic, not the primary optical loopback result and not necessarily a per-video-frame SurfaceFlinger present-fence measurement.
3. **Actual received-video panel presentation:** the time the received video pixels become visible on the tablet panel. The current optical path does **not** directly timestamp this event. A target-overlay present fence timestamps the test target, not the received-video SurfaceView. A reliable panel-photon measurement requires an output-frame-specific present fence for the video surface or an external photodiode/high-speed-camera measurement.

The receiver timestamp is taken immediately after the native `FrameSink` invokes `g_screen->post(f)` and that renderer-input handoff returns. It is therefore before the renderer thread's EGL draw/swap and before compositor presentation of the received video. Source sample timestamps are optional RF/decoder metadata and are never substituted for this receiver-output timestamp. Target timestamps use a separate display clock event. The UI and exported result now name these boundaries explicitly.

### Physical one-frame regression — device-side evidence

The host replay and PAL/NTSC integration tests establish the capture contract but cannot prove that a physical receiver continuously delivers fields. The device capture now exposes the counters needed to locate a one-field symptom without treating one accepted session or one callback as a frame count:

- `frameCallbacks`: every final selected-mode `FrameSink` callback seen while optical capture is enabled.
- `frameStarts` / `frameContinuations`: callbacks beginning at raster row zero and subsequent strips.
- `outputFramesDetected`: completed output fields (the final strip reaches the bottom); this is deliberately not the number of callback strips.
- `rowsSubmitted` / `rowsEnqueued`: unique raster rows offered to the bounded queue and successfully queued.
- `incompleteFields`: a new row-zero field arrived before the previous field completed.
- `geometryRejects`, `identityRejects`, `continuationRejects`, `queueRejects`: reason-coded capture failures.

Starting capture mid-field intentionally discards that partial field and waits for the next row-zero boundary. It must not reject subsequent fields. The capture epoch drains stale rows, resets its counters and requires a fresh row-zero start. Regression tests cover this start-mid-field recovery and interrupted-field accounting.

For a physical receiver run, compare the counters together:
- No callbacks means the final FrameSink path was not reached.
- Callbacks without row-zero starts, or continuation rejections, indicate a field-boundary/identity problem.
- Many starts but few completions plus incomplete-field counts indicate fields are being interrupted before the bottom strip.
- Completed fields with low enqueued rows or queue rejects indicate capture-queue pressure.
- Many completed fields and rows with poor optical observations points downstream to ROI/target correlation rather than frame delivery.

No physical-device result is claimed until these counters are collected on the affected receiver after the current build. Do not mark the one-frame hardware regression resolved from host CI alone.

### Validation

Automated native, sanitizer and Android CI must pass on the final PR head. Physical comparison against the external optical/Bardwell measurement remains necessary for absolute latency accuracy; host tests validate software timestamp boundaries and field accounting, not panel-photon timing.
