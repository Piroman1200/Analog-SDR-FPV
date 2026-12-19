## Bug report / implementation scope

**Observed behaviour**
- The optical latency test refuses to start in Fusion mode.
- The UI explains that it would measure the A-path raster rather than the assembled fused output.
- The test has also been observed to detect only one transition/frame and report latency higher than independent optical measurements.

**Expected behaviour**
- Measure the actual raster presented by the currently selected mode, including the assembled Fusion output.
- Do not silently substitute A-path timestamps for Fusion output timestamps.
- Detect enough valid transitions to produce a meaningful result; explicitly report insufficient samples rather than publishing a one-sample estimate.

**Investigation starting points**
- `OpticalLatencyOverlay.kt`: start-run rejection and transition/sample accounting.
- `native/jni/fpvdroid_jni.cpp`: `startOpticalMeasurement`, optical line capture and frame-commit timestamps.
- `native/render/optical_latency.cpp`, `optical_session.cpp`: native measurement pipeline.

**Acceptance criteria**
1. Fusion is measured at the fused-output boundary, not the A decoder.
2. All modes use the same well-defined source-to-visible-display latency definition.
3. Transition detection rejects duplicate, incomplete and stale frame observations.
4. Add automated tests for one-sample, dropped-frame and Fusion timestamp cases.
5. Keep host pipeline diagnostics separate from source-to-display latency.

**Status**
Draft tracking PR only. No implementation is included yet; this PR records the defect and acceptance criteria for a focused implementation.