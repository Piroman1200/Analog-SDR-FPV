# PERF-001 — Quality/latency profiles and pipeline telemetry

**STATUS:** PARTIAL — implementation is on PR #145; exact-head CI is running; physical hardware acceptance has not been performed.

**Branch:** `agent/gpt-6/pipeline-quality-latency-stats`

**Current implementation head at handoff:** `f1e6af3191de8cbf2b40ff7e881b613b50f3f8c0`

## Feature checklist

- [x] Define module boundaries and queue/concurrency invariants in `docs/pipeline-architecture-and-metrics.md`.
- [x] Extract reusable fixed-memory stage metrics into `native/radio/pipeline_metrics.h`.
- [x] Measure USB callback, bank queue wait, DSP processing, decode queue wait and decoder block processing.
- [x] Report bank/decode queue occupancy and capacity.
- [x] Report sample count, average, approximate p50/p95/p99 and maximum; percentile values are histogram bucket upper bounds.
- [x] Add native CTest coverage for empty state, average, maximum, percentile buckets and reset.
- [x] Add Quality, Balanced, Low latency and Custom picture presets.
- [x] Preserve existing per-control preferences on upgrade by defaulting existing installations to Custom.
- [x] Add Android status parsing, backwards-compatibility handling and Signal-tab diagnostics.
- [x] Add Android scenario tests for preset application/manual override and parser tests for telemetry.
- [x] Document measurement boundaries, validation gates and hardware-only limitations.
- [x] Add a reusable pull request checklist template.

## Changed paths

- `.github/pull_request_template.md`
- `README.md`
- `docs/pipeline-architecture-and-metrics.md`
- `native/radio/pipeline_metrics.h`
- `native/radio/radio.h`
- `native/radio/radio.cpp`
- `native/radio/radio_status.cpp`
- `native/radio/decode_queue.h`
- `native/tests/pipeline_metrics_tests.cpp`
- `native/CMakeLists.txt`
- Android Settings, MenuView, MainActivity and RadioStatus.
- Android scenario and status parser tests.

## Validation

- Local C++ metric-header smoke compile was run with g++ C++20 and warnings-as-errors before extraction into the reusable header.
- GitHub Actions exact-head workflows were triggered for PR #145:
  - Android workflow run: `49366347210`
  - Native workflow run: `49366346981`
- At this handoff, workflow jobs were still running; no green result is claimed.
- Physical RTL8812BU/camera/RF/display tests: NOT RUN.

## Known limitations

- Percentiles are approximate upper bounds from a fixed logarithmic histogram, cumulative since adapter open, not rolling-window percentiles.
- Stage timings do not include USB wire time before the callback, camera/transmitter delay, RF propagation, physical display scanout or every compositor stage.
- Existing Fusion algorithms and optical/physical acceptance protocols are preserved; this PR does not claim new hardware validation or all future RF algorithm improvements.
- PR remains draft pending exact-head CI and independent review.

## Next action

Wait for both exact-head workflows to finish, fix every actionable failure, rerun the full relevant matrix on the resulting final SHA, then request independent review. Keep hardware acceptance explicitly NOT RUN until real target-device evidence is attached.
