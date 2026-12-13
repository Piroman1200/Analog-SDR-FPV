# 004 - LAT-001 (#78): native observer -> session pipeline, ROI selection and alignment

TASK ID: #78 / LAT-001  STATUS: PARTIAL
Base: PR #101 head 6f53e5c (stacked on #99). Branch: agent/lat-001-pipeline-wiring. Advisory only (AGENTS.md); independent review required.

## FINDINGS
- FACT: decoder line times (steady_clock, native) and `System.nanoTime()` frame-commit times share CLOCK_MONOTONIC (OPTICAL_LINE_CAPTURE.md); the pipeline relies on that and does not convert clocks.
- FACT (synthetic): with interlaced rows (row = 2*i + parity) a field delivers ~half the ROI rows; measured `min_rows` follows that (78 of 156) rather than a fixed value.
- INFERENCE: first-pixel median read ~10 ms below the injected 140 ms in the synthetic run (130 ms); correlator ties on a plateau about one field wide. Bias <= one field period (20 ms PAL) until measured on hardware.
- UNVERIFIED: real decoder `picture_row`/parity layout, whether every line reaches CompletedLine, camera exposure behaviour, and whether the on-screen video inset (feedback) region is rejected by the mid-grey criterion.
- RISK: Kotlin PRBS dwell is 300-450 ms while `OpticalTransitionSequence` defaults to 125-197 ms; the session never uses its own emitter here, so this is harmless today but the two should be unified.

## IMPLEMENTATION
1. `native/radio/optical_roi_calibrator.{h,cpp}`: `OpticalRoiCalibrator` (cell statistics, largest active rectangle, edge margins) and `OpticalRoiCoverage` (rows per field -> `min_rows`).
2. `native/render/optical_measurement.h` (header-only): `OpticalMeasurement` state machine Calibrating -> Verifying -> Measuring -> Done/Failed with per-run invalidation on source/decoder generation change.
3. JNI `Native.opticalPump(maxRows)`: drains commits then lines into the pipeline, returns fixed-size status JSON. Per-row JSON is no longer on the UI path (addresses the PR #101 concern).
4. Kotlin: `OpticalLatencyOverlay.updateMeasurement` shows stage, ROI, coverage, run counts, median/MAD; poller uses `opticalPump`.
5. CMake: calibrator in radio sources; `kp_optical_measurement_tests` target (`optical_measurement` ctest).

## TESTS
Host `g++ -std=c++20 -O2 -Wall -Wextra -Werror`:
- `optical_measurement_tests` PASS (also under `-fsanitize=address,undefined`): rectangle selection, end-to-end recovery of injected 140 ms (first-pixel 130 ms, full-ROI 140 ms, 5 runs) and 85 ms (tracked), generation-change discard + recalibration, static picture -> `no_roi` with no latency value, waiting without commits, bad commits rejected.
- Existing `optical_roi_observer`, `optical_line_capture`, `optical_session`, `optical_correlation`, `optical_sequence`, `optical_latency` tests PASS.
- JNI pump body compiled and run against a fake JNIEnv (valid JSON, inactive and active paths).
NOT run: CMake/ctest (cmake not installed here), Android/Gradle build, Kotlin compile, repository CI, any hardware or camera.

## CONCERNS
- Android build and Kotlin are unverified; CI must build them.
- The 20-run target is hard-coded in the overlay text; keep in sync with `Config::target_runs`.
- ROI is automatic only; no manual override or on-screen ROI preview.
- Calibration restarts on any stream generation change; a flaky USB stream could prevent reaching Measuring.
- HWUI frame commit is not scanout; #78 stays open until bench data exists.

## HANDOFF
1. Review/CI of this branch on top of #101 (and #99 merge order).
2. Bench: >= 20 runs per receiver; report median/MAD for first-pixel and full-ROI; confirm ROI placement and `min_rows` on real decoder output; check the video-inset region is excluded.
3. Decide whether to add a manual ROI override and unify the PRBS dwell between Kotlin and `OpticalTransitionSequence`.
