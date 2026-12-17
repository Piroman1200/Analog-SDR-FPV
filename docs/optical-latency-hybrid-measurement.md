# Optical latency hybrid measurement — implementation scope

## Purpose

The optical loopback result currently has two distinct endpoints: the target's display presentation event and the first/full decoded-raster observations. The first changed row is the appropriate comparison for an external first-visible-change measurement; full-frame completion intentionally includes interlaced-field completion. Neither is the received preview's final on-screen presentation time.

The implementation must not collapse these endpoints into one number or apply an assumed USB/CPU delay correction.

## Upstream reference and reuse boundary

Reference: https://github.com/joshuabardwell/fpv-latency-tool

The upstream repository's license could not be verified (no LICENSE, LICENSE.txt or COPYING file was present at the inspected default-branch paths). Therefore this project must not copy upstream source or substantial implementation text. The following are independently specified measurement concepts, not copied code:

- characterize each transition against its own local pre-transition baseline and post-transition plateau;
- estimate noise robustly with median absolute deviation (MAD);
- distinguish first detectable departure from the baseline from the time the signal reaches its settled level;
- report signal-quality warnings rather than silently accepting ambiguous, low-SNR or slow-ramp edges;
- report first-pixel, full-frame and their arithmetic mean using the same source transition as the zero point.

## Current implementation that must be preserved

- PRBS correlation over the live decoded raster, including the existing delay search and peak-agreement/peak-margin rejection.
- First-change and full-frame measurements remain independent.
- Full-frame completion continues to require the adjacent opposite-parity field; do not regress the stale-field fix from PR #195.
- Per-run presentation timestamps remain pinned to one provider: SurfaceFlinger present fence or HWUI frame-commit proxy.
- Bounded SPSC decoded-line capture and opt-in host pipeline instrumentation from PR #194.
- Normal video receive/display path remains unchanged when the diagnostic is disabled.

## Required hybrid measurement changes

1. **Transition characterization.** For every responsive row and target transition, estimate local baseline and plateau from samples on either side of the transition. Estimate local noise using MAD. Set the detection band from the larger of a noise-derived floor and a small amplitude-relative floor. Determine:
   - first departure: earliest persistent sample outside the baseline band;
   - settled: earliest sample inside the plateau band.
   Require monotonic transition direction and reject missing/unstable baseline or plateau windows. Do not use a global threshold shared across all transitions.
2. **Quality diagnostics.** Count and report low-SNR, ambiguous/multiple-crossing, slow-ramp and unsteady-level observations. These warnings must not be presented as proof of a particular physical cause. Reject a metric if too few clean transitions remain.
3. **Three comparable metrics — paired average implemented.** Keep first-change and full-frame metrics. The native analyzer now calculates each average sample from first/full values belonging to the same target transition, exports it through JNI and displays it in Android. It does not average independent medians. Synthetic PAL/NTSC tests assert that the paired average remains between its endpoints. The first-change endpoint still uses the established midpoint crossing; departure and settled values are supplementary transition-characterization metrics and do not silently replace that endpoint.
4. **Host pipeline breakdown — implemented in diagnostic UI.** The opt-in capture now aggregates callback-to-enqueue, bank queue residence, demodulation service, decode queue residence and decoder-to-line-callback intervals once per emitting bank identity. The UI keeps the latest 256 unique-bank samples and reports medians. These values diagnose host processing; they are not added to or subtracted from source-time latency. Decoder service and callback intervals remain separate from sample-acquisition time.
5. **Target display scheduling — implemented in diagnostic UI.** The target-state selection/request time is captured before scheduling the next Choreographer callback. The native telemetry exports request-to-vsync and vsync-to-present separately, and the result UI reports their medians. SurfaceFlinger present-fence time is a compositor presentation proxy; the HWUI fallback is a frame-commit proxy. Neither measures panel illumination.
6. **Received preview endpoint.** Do not claim end-to-end glass-to-glass latency until the received SurfaceView frame has a trustworthy presentation timestamp in the same clock domain. Decoder callback, buffer submission and CPU completion are not substitutes for actual display presentation. If that endpoint cannot be instrumented on a device, explicitly report it as unavailable.
7. **Calibration.** Keep adapter USB-transfer/acquisition offset uncorrected until a controlled physical reference or trustworthy adapter clock mapping establishes both its value and uncertainty. Never hard-code a guessed 35–40 ms correction.

## Validation checklist

- Synthetic PAL and NTSC tests cover known delay, noise, baseline drift, unequal black/white levels, slow ramps, flicker, missing rows, opposite-parity stale data and source/decoder restarts.
- [x] Add per-transition second-earliest departure and 90th-percentile settled timing, with robust local baseline/plateau estimates and MAD quality flags.
- [ ] Verify first-departure <= settled for every accepted transition on PAL and NTSC replay.
- [x] Verify average is computed from paired transition samples and lies between the paired first/full values (synthetic PAL/NTSC assertions added; execution still pending).
- [x] Add per-transition second-earliest departure and 90th-percentile settled timing, with robust local baseline/plateau estimates and MAD quality flags.
- [ ] Verify first-departure <= settled for every accepted transition on PAL and NTSC replay.
- [x] Add synthetic slow-ramp, low-SNR and flicker/unstable-plateau warning fixtures (execution pending).
- [ ] Add explicit multiple-crossing/ambiguous-edge assertions and verify rejection thresholds.
- [ ] Verify host timing aggregation deduplicates emitting bank generation/sequence and ignores unavailable zero timestamps.
- [ ] Verify request-to-vsync and vsync-to-present are non-negative, monotonic and kept separate from optical decoder latency.
- Run native CMake/CTest, sanitizers, Android unit/instrumentation tests and exact-head CI.
- Hardware acceptance: repeat the same physical start/end boundary with a high-speed camera and report uncertainty. Software tests do not establish panel-photon accuracy.

## Current status

PR #194 already adds opt-in host-pipeline timestamp propagation and JSON export. That instrumentation is diagnostic only; it does not yet calibrate source acquisition time or measure the received preview's final panel presentation. The paired average, deduplicated host-stage summaries, target request-to-vsync/vsync-to-present breakdown and local transition characterization are implemented. The final optical result also snapshots the existing native EGL display-timing window for received SurfaceView frames: display-reported shown top/bottom ages when available, otherwise compositor/front-buffer estimates, explicitly labelled as a concurrent ~1 s window rather than a frame-paired measurement. Bank sequence × samples-per-bank and host bank-callback timestamps are fit over up to 256 unique banks to estimate relative source sample-rate drift (ppm from the declared sample rate) and residual MAD. `BankMeta::end_us` is not treated as an absolute clock: it is a chip-side relative interval. USB callback/transport jitter remains in the fit residuals, and no absolute acquisition offset is inferred or corrected. For each responsive row the analyzer estimates local pre-transition baseline and post-transition plateau using medians, estimates noise with MAD, detects first departure at max(3×baseline MAD, 10% contrast), and detects settling at 90% of local contrast. Per-transition departure uses the second-earliest row; settled timing uses the 90th-percentile row. It exports baseline MAD, plateau MAD, contrast, departure and settled timings, plus low-SNR, unstable-plateau, repeated-midpoint-crossing and slow-ramp warnings to the Android UI. A departure-to-90%-settled interval over 20 ms is flagged as a slow transition; this is a quality warning, not a latency correction. Repeated crossings are detected with hysteresis around the midpoint to identify flicker/edge recrossing. Synthetic tests now cover slow ramps, low-SNR warnings and 10 Hz luminance flicker; execution is still pending. Frame-paired received-preview presentation timestamps and absolute source-clock offset calibration remain outstanding, as does physical bench validation. This document deliberately records those boundaries rather than claiming the discrepancy is fixed.
