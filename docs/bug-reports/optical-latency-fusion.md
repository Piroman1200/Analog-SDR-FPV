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

### Measurement boundary and validation

The receiver-side timestamp is the final selected-mode `FrameSink` callback, after `g_screen->post()` has accepted the frame. It is not a SurfaceFlinger present timestamp for the video frame itself. The target uses its own display presentation timestamp. The concurrent `Screen::latency` summary remains a separate renderer/display diagnostic; these endpoints must not be conflated.

Automated native and Android CI must pass on the final PR head. Physical comparison against the external optical/Bardwell measurement is still required; host tests validate timestamp selection and accounting, not absolute hardware latency accuracy.

**Status:** implementation present; awaiting final-head CI, independent review and device validation.
