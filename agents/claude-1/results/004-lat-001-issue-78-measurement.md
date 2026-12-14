# 004 — LAT-001 optical measurement coordinator

TASK ID: #78 / LAT-001. STATUS: PARTIAL.
Base: ROI observer slice in PR #101, now based on #99's merged dense-raster capture implementation.
Branch: `agent/claude-1/lat-001-measurement`.

## Implementation
- Adds `OpticalMeasurement`, joining decoded ROI observations to the existing first-pixel and full-frame `OpticalLatencySession` correlators.
- Accepts caller-supplied presentation timestamps and decoder line observations; it does not invent a clock conversion or infer panel scanout.
- Resets the active run when the source or decoder generation changes, preventing observations from different streams from being correlated.
- Adds native tests for the coordinator and its run/generation lifecycle.
- Compiles the coordinator into the Android JNI shared library, not the radio library, because it depends on render-layer session code.

## Validation
Exact-head native and Android CI is required. Synthetic timing tests are not hardware calibration.

## Remaining work
- The coordinator is compiled but not yet connected to JNI calls or Android lifecycle controls.
- ROI selection/alignment UI and real decoder picture-row/parity mapping remain open.
- HWUI frame-commit is not physical panel scanout. No trustworthy panel-presentation timestamp or latency value is produced.
- Hardware acceptance on an actual receiver/camera/display path remains outstanding.
- Issue #78 remains open.
