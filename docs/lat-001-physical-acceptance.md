# LAT-001 — Physical optical-loopback acceptance

**Status: NOT RUN — hardware required.**  
**Tracking:** issue #78. This PR is deliberately separate from the software implementation PRs. Do not mark this validation complete from CI, synthetic replay, emulator tests, or code review.

## Purpose

Validate the end-to-end optical measurement path on real receiver, decoder, camera, and display hardware. Establish whether the reported first-changed-row and two-field full-frame metrics are repeatable, and quantify their uncertainty against an independent optical timing reference where available.

## Required equipment and configuration record

Record before testing:

- Android device manufacturer/model, Android build, display mode and refresh rate.
- Whether the device uses the API 35+ SurfaceControl present-fence timestamp path or the explicitly labelled HWUI frame-commit fallback.
- FPV receiver, video standard (PAL/NTSC), decoder/USB interface, camera, lens, and firmware/software versions.
- Camera-to-display geometry, focus, exposure, gain, frame rate, and any automatic exposure/focus settings.
- Lighting level and conditions, including reflections, flicker, and ambient-light changes.
- App commit, APK hash, test date, operator, and all relevant app settings.
- Independent reference instrument and calibration details, if used.

## Test matrix

Run each applicable configuration separately; do not combine results from different devices, timestamp sources, standards, or camera/display chains.

- [ ] PAL input.
- [ ] NTSC input.
- [ ] API 35+ device using present-fence timestamps.
- [ ] Older/unsupported device using the HWUI commit-proxy fallback (recorded as a proxy, not panel scanout).
- [ ] Normal indoor lighting.
- [ ] Low-light conditions.
- [ ] Reflective/glare-prone setup.
- [ ] Different supported aspect ratios and display modes.
- [ ] Picture-in-picture or other overlays, if supported by the intended use case.

## Procedure

1. Assemble the actual **Android display → FPV camera → analog RF link → receiver/demodulator → decoder/USB interface → Android app** loopback path. Aim the FPV camera at the device display so the displayed test target is visible in the decoded incoming video. Photograph the setup and record the configuration above.
2. Confirm that the guided ROI alignment identifies the intended high-contrast target. Repeat alignment after changing lighting, aspect ratio, or camera position.
3. For each configuration, perform at least 20 completed measurement runs. Preserve each run's raw/exported diagnostics, sample count, median, MAD, robust spread, agreement, peak margin, first-changed-row result, and full-frame result.
4. Repeat the 20-run series at least three times, restarting the app and re-establishing the video source between series. Record failed, aborted, and rejected runs; do not silently discard them.
5. Interrupt the source, remove/reconnect USB, background/foreground the app, and stop the diagnostic. Confirm that stale observations are not combined with a new generation and that the UI/display returns to its normal state.
6. Where a calibrated photodiode/oscilloscope or equivalent independent optical reference is available, independently time the displayed target transition and the corresponding returned optical transition at the FPV camera/display path. Compare the reference interval with the app's optical-loopback estimate. Record the measurement points, instrument bandwidth, sample rate, calibration, trigger definition, and uncertainty. The reference setup must observe both ends of the interval; measuring only the Android display transition does not independently validate the complete loopback delay. Without a suitable reference, report repeatability only; do not claim absolute glass-to-glass accuracy or physical panel-scanout accuracy.
7. Repeat any failed configuration after correcting the setup. Preserve the original failed evidence and explain the corrective action.

## Pass/fail criteria

A configuration passes only when all applicable conditions below are demonstrated and the evidence is attached to this PR:

- ROI alignment consistently selects the intended target; ambiguous or low-contrast scenes are rejected rather than silently accepted.
- First-changed-row results are explicitly treated as line-quantized; full-frame results are emitted only from valid adjacent opposite-parity fields.
- Missing fields, sequence gaps, parity mismatches, source restarts, invalid timestamps, and timestamp-source changes invalidate or reject the affected run; no stale or mixed-generation result is reported.
- At least 20 valid runs are collected per test series, with failures and rejections accounted for.
- Median, MAD, robust spread, sample count, agreement, and peak-margin diagnostics are retained and reported for each metric independently.
- Three repeated series are sufficiently consistent for the stated use case. State the observed spread and justify the acceptance threshold; do not invent a tolerance after seeing the results.
- Lifecycle/source-interruption tests do not leave capture running, retain stale measurements, or leave the diagnostic UI active.
- If absolute latency accuracy is claimed, comparison with an independent calibrated optical reference demonstrates that the error is within a pre-declared tolerance, including reference and timestamp uncertainty. If this condition is not met or no reference is available, limit the conclusion to repeatability and clearly state that absolute accuracy is unverified.

## Evidence required before closing this PR

Attach a completed result table for every tested configuration, raw measurement exports/logs, setup photographs, device/software versions, failures and deviations, and a short conclusion. Include:

| Configuration | Runs | Median | MAD | Robust spread | Invalid/rejected | Timestamp source | Reference error/uncertainty |
|---|---:|---:|---:|---:|---:|---|---|
| Not tested | — | — | — | — | — | — | — |

Do not replace “Not tested” with an estimate. Mark each matrix item pass, fail, or not applicable with a reason.

## Merge policy

This PR remains open until the real-world test evidence is attached and reviewed. Merging the implementation PRs does not satisfy this acceptance task. Conversely, this test-only PR does not block compilation of software that is otherwise ready; it blocks claiming LAT-001 hardware acceptance or release readiness for that measurement capability.
