# 003 — LAT-001 ROI observer slice

TASK ID: #78 / LAT-001. STATUS: PARTIAL.
Base: #99 merged to main as `1c6c30e4e39c1c4ae01ccf40d4d7631d800e0457`.
Branch: `agent/claude-1/lat-001-slices`.

## Implementation
- Adds `OpticalRoiObserver` for configured picture-row and luma-bin regions.
- Uses explicit validity flags, hysteresis thresholds, unique-row accounting, and source/decoder generation tracking.
- Emits first-pixel evidence separately from full-ROI evidence. Mixed, under-covered, undecided, or invalid rows are not interpolated.
- Keeps the observer fixed-storage and allocation-free after construction.
- The dense raster polling implementation is inherited from #99: 2048-row batches are drained on a dedicated HandlerThread, not the UI thread.
- The overlay explicitly states that HWUI frame-commit time is not physical panel scanout time.

## Tests
- Native observer tests cover stable fields, within-field transitions, missing/undecided/flagged rows, generation changes, invalid configurations, and a synthetic PAL field sequence recovering an injected 140 ms delay.
- Full repository CI is required for acceptance; no physical camera/display validation is claimed.

## Remaining work
- The observer is not yet connected through JNI to `OpticalLatencySession`.
- ROI selection/alignment UI and real decoder row/parity mapping remain open.
- HWUI frame commit is not a panel-present timestamp. No physical latency value is produced.
- Issue #78 remains open until the complete measurement path and hardware validation are finished.
