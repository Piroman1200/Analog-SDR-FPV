# 003 — LAT-001 (#78) advisory slices by claude-1

TASK ID: #78 / LAT-001  STATUS: PARTIAL
Base: origin/lat-001-dense-raster-capture (PR #99). Branch: agent/claude-1/lat-001-slices (local; not pushed, no credentials).

## FINDINGS
- FACT: #99 polls every 33 ms and drains <=512 rows per poll (~15.5k rows/s). PAL ~15.6k and NTSC ~15.7k lines/s if every line completes. INFERENCE: backlog can grow slowly; 1024-entry queue only buys time.
- UNVERIFIED: whether every line (vs. active lines only) reaches CompletedLine; picture_row vs. field-parity mapping (the observer therefore takes `min_rows` rather than assuming interlace layout).

## IMPLEMENTATION
1. MainActivity.opticalPoll drains up to 4 full 512-row batches per poll while a batch comes back full; `OpticalLatencyOverlay.updateCapture` now returns the batch row count. Android build NOT run.
2. New `native/radio/optical_roi_observer.{h,cpp}`: classifies dense line records inside a configured picture-row x luma-bin ROI (hysteresis, required decoder flags, no holdover, duplicate-row rejection), per field emits separate first-pixel evidence (earliest source-line time of a row in the new state; line-quantized) and full-ROI evidence (all required rows agree; time = latest row completion). Mixed/undecided/under-covered fields are omitted, never interpolated; source/decoder generation change drops established state. Fixed storage, no allocation.
3. Overlay status now states explicitly that a presentation timestamp is unavailable (frame-commit proxy only).
Tests: `native/tests/optical_roi_observer_tests.cpp` (+ CMake target `optical_roi_observer`), incl. synthetic PAL-field end-to-end that recovers an injected 140 ms delay through OpticalLatencySession.

## TESTS
Host g++ -std=c++20 -O2 -Wall -Wextra -Werror: optical_roi_observer_tests PASS, optical_line_capture_tests PASS. NOT run: full CMake/ctest, Android build, repository CI, any hardware.

## CONCERNS
- Observer is NOT yet wired through JNI to OpticalLatencySession; ROI selection/alignment UI is still missing, so no latency value is produced (intended).
- Each poll formats up to 2k rows of JSON (~100+ KB per batch) on the UI thread; consider moving the poller off the main thread or binary transport.
- HWUI frame-commit is not scanout; a physical result needs a bench run (camera at screen, known-latency reference).

## HANDOFF
1. Review/merge items 1-3 into or on top of #99; run repo CI.
2. Wire OpticalRoiObserver + OpticalLatencySession via a bounded JNI call; add ROI selection/alignment and per-run source-generation invalidation.
3. Resolve the picture_row/parity mapping on real decoder output and set `min_rows` accordingly.
4. Bench: repeat >=20 runs per receiver, report median/MAD for first-pixel and full-ROI; keep #78 open until then.

## Addendum — slice 4 (branch agent/claude-1/lat-001-measurement, stacked on #101)
`native/radio/optical_measurement.{h,cpp}` + `native/tests/optical_measurement_tests.cpp`: a bounded native coordinator joining OpticalLineSample -> OpticalRoiObserver -> OpticalLatencySession. Video alone never yields a value (needs caller-supplied presented timestamps); a source/decoder generation change discards the whole run (never splices across a restart); abort/clear/finish start a fresh deterministic run. Host tests and ASan/UBSan (new + roi observer tests) PASS. NOT done: JNI exposure, Android ROI selection/alignment UI, presented-timestamp labelling (HWUI frame-commit is a proxy; the caller must label results accordingly), repository CI, hardware.
