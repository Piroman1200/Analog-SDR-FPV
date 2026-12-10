# HW-002 measurement record

Use this sheet for a controlled run of the protocol in
[`results/002-video-path-latency.md](../results/002-video-path-latency.md).
Do not fill missing values from estimates. Keep each configuration in a separate
record and retain raw optical event data alongside the summary.

## Run identity

| Field | Value |
|---|---|
| Run ID / date / operator | |
| Git commit / APK version | |
| Phone / SoC / Android version | |
| Adapter model / revision / USB bridge | |
| USB connection / negotiated speed | |
| Display mode / refresh rate / resolution | |
| RF source / camera / VTX / channel | |
| Region / ambient temperature | |
| Device thermal state at start and end | |
| Sample rate (20 or 40 MS/s) | |
| Decoder settings (comb, smooth lines, strips) | |
| Vsync / front-buffer mode | |
| Test duration | |

## Internal timing summary

All durations are milliseconds unless stated. Percentiles must be calculated
from individual event samples, not averages of periodic UI counters.

| Metric | p50 | p95 | p99 | max | sample count |
|---|---:|---:|---:|---:|---:|
| Bank queue residence | | | | | |
| DSP service | | | | | |
| Decode queue residence | | | | | |
| Decode service | | | | | |
| Row-complete to callback arrival | | | | | |
| Screen handoff | | | | | |
| Render take to texture upload end | | | | | |
| Swap duration | | | | | |
| Source timestamp to screen handoff | | | | | |
| Source timestamp to EGL present timestamp | | | | | |

| Counter | Value |
|---|---:|
| Bank queue occupancy p50 / p95 / max | |
| Decode queue occupancy p50 / p95 / max | |
| Dropped banks | |
| Dropped decode blocks | |
| FrameGate-hidden pictures | |
| Decoder reacquisitions / stream restarts | |
| CPU load (method and value) | |
| Frame / strip cadence | |

Record whether EGL presentation timestamps were actually available. If not,
label the compositor-derived value as an estimate; do not report it as photon
presentation time.

## Optical glass-to-screen summary

| Metric | p50 | p95 | p99 | min | max | transitions |
|---|---:|---:|---:|---:|---:|---:|
| First visible pixel change | | | | | | |
| 50% of defined display ROI changed | | | | | | |

| Optical setup / uncertainty term | Value |
|---|---|
| High-speed camera model and frame rate | |
| Exposure / shutter mode | |
| Global or rolling shutter | |
| ROI sensor-row positions (LED and display) | |
| LED transition source and measured transition time | |
| Frame quantisation | |
| Estimated rolling-shutter skew | |
| Display refresh and scanout direction | |
| Number of runs / transitions | |
| Uncertainty calculation and confidence assumptions | |

Raw event CSV columns:

`run_id,config_id,event_id,led_transition_frame,first_change_frame,half_roi_frame,notes`

Store frame indices as integers and preserve the original recording. Convert frame
differences to milliseconds using the measured camera frame period; do not round
individual events before calculating distributions.

## Configuration comparison

| Config ID | Single variable changed from baseline | First-change p50 / p95 | 50%-change p50 / p95 | Drops / reacquisitions | Notes |
|---|---|---|---|---|---|
| baseline | None; default settings | | | | |
| strips | | | | | |
| comb | | | | | |
| sample rate | | | | | |
| presentation mode | | | | | |
| fusion disabled/enabled (only when implemented) | | | | | |

## Acceptance and interpretation

- [ ] At least 100 optical transitions per configuration across multiple runs.
- [ ] Same RF chain, display, refresh, camera frame rate and exposure for comparisons.
- [ ] Internal and optical measurements were collected in the same configuration.
- [ ] p50, p95, p99, max, sample count and uncertainty are reported.
- [ ] Queue drops, FrameGate concealment and decoder reacquisition are reported.
- [ ] No stage service time is confused with queue residence or end-to-end age.
- [ ] No compositor estimate is described as a measured photon timestamp.
- [ ] No improvement is claimed without a same-hardware before/after comparison.

**Status:** A blank template is not a measurement. HW-002 remains PARTIAL until
a real target-device run and its raw evidence are attached.
