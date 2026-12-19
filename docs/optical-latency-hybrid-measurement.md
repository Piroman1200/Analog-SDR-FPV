# Optical latency hybrid measurement — implementation scope

## Purpose

The optical loopback result currently has two distinct endpoints: the target's display presentation event and the first/full decoded-raster observations. The first changed row is the appropriate comparison for an external first-visible-change measurement; full-frame completion intentionally includes interlaced-field completion. Neither is the received preview's final on-screen presentation time.

The implementation must not collapse these endpoints into one number or apply an assumed USB/CPU delay correction.

## Timestamp boundaries — do not conflate these endpoints

The optical result and the received-preview display diagnostic answer different questions:

| Event | Timestamp / boundary | Meaning | Does not mean |
|---|---|---|---|
| PRBS target presentation | `presented_s` recorded by `record_presented()`; selected provider is SurfaceFlinger present-fence or the HWUI frame-commit fallback | Time the target transition is submitted/presented by the Android display pipeline | A direct photon/scanout timestamp. The HWUI fallback is only a commit proxy. |
| Receiver output | `receiver_output_time_s`, sampled from the host steady clock at the final selected-mode `FrameSink` callback, after Fusion assembly, `FrameGate`, and `g_screen->post()` | When the decoded raster reaches the app's receiver-output callback boundary | When that received raster is actually presented or illuminated by the Android panel. |
| Received-preview presentation diagnostic | Per-present EGL/display timing, paired by the exact renderer present ID; otherwise the documented compositor/front-buffer expected estimate | Concurrent estimate of the received preview's age at the display-presentation boundary | A one-to-one association between a particular PRBS target transition and a particular received preview frame. It is not the optical correlation endpoint. |
| Panel photons / physical scanout | Not timestamped by the current implementation | Actual visible illumination of the received video on the panel | Cannot be inferred from `g_screen->post()`, an EGL submit timestamp, or an HWUI commit callback. Requires an external optical instrument such as a photodiode or high-speed camera. |

The optical correlation uses the target-presentation timestamp as its reference and `receiver_output_time_s` as its observation. Its result is therefore **target-presentation-to-receiver-output-callback latency**. It is not end-to-end latency to the received preview's panel presentation. Keep the separately reported received-preview timing and renderer pipeline stages separate; do not add them to, subtract them from, or rename the optical result as display-present latency.

For a physical comparison, define the same start/end boundaries in the external measurement. A camera that observes the target and the received inset can validate an end-to-end visible loopback interval, but cannot by itself identify USB-only delay. Panel scanout/illumination claims require an optical measurement at the panel.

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
- Bounded SPSC decoded-line capture and opt-in host pipeline instrumentation, enabled only for the optical diagnostic.
- Normal video receive/display path remains unchanged when the diagnostic is disabled.

## Required hybrid measurement changes

1. **Transition characterization — implemented.** For every responsive row and target transition, the analyzer estimates a local baseline median from the pre-transition window and a local plateau median from the post-transition window. MAD estimates local noise. First departure is the first sample exceeding max(3×baseline MAD, 10% of local contrast); settled is the first sample reaching 90% of local contrast. Per-transition departure is the second-earliest responsive row; settled is the 90th-percentile row. Missing or insufficient windows are omitted. The established midpoint crossing remains the first-change latency endpoint; these are supplementary transition diagnostics.
2. **Quality diagnostics — implemented.** Export low-SNR, unstable-plateau, repeated-midpoint-crossing, slow-ramp and ambiguous-correlation flags. A departure-to-settled interval over 20 ms is flagged as a slow ramp. Warnings describe signal quality, not a proven physical cause. Explicit multiple-crossing/ambiguous fixture assertions and threshold tuning remain validation work.
3. **Three comparable metrics — paired average implemented.** Keep first-change and full-frame metrics. The native analyzer now calculates each average sample from first/full values belonging to the same target transition, exports it through JNI and displays it in Android. It does not average independent medians. Synthetic PAL/NTSC tests assert that the paired average remains between its endpoints. The first-change endpoint still uses the established midpoint crossing; departure and settled values are supplementary transition-characterization metrics and do not silently replace that endpoint.
4. **Host pipeline breakdown — implemented in diagnostic UI.** The opt-in capture now aggregates callback-to-enqueue, bank queue residence, demodulation service, decode queue residence and decoder-to-line-callback intervals once per emitting bank identity. The UI keeps the latest 256 unique-bank samples and reports medians. These values diagnose host processing; they are not added to or subtracted from source-time latency. Decoder service and callback intervals remain separate from sample-acquisition time.
5. **Target display scheduling — implemented in diagnostic UI.** The target-state selection/request time is captured before scheduling the next Choreographer callback. The native telemetry exports request-to-vsync and vsync-to-present separately, and the result UI reports their medians. SurfaceFlinger present-fence time is a compositor presentation proxy; the HWUI fallback is a frame-commit proxy. Neither measures panel illumination.
6. **Received preview endpoint — same-present pairing implemented.** The native renderer associates each submitted picture's top/bottom source-line timestamps with the exact EGL present ID. When the display reports `EGL_DISPLAY_PRESENT_TIME_ANDROID`, that present ID resolves to its display-presentation timestamp. The latency meter now retains a same-present `(top age + bottom age) / 2` sample and exports its median and p95, rather than averaging independently pooled top/bottom medians. It also reports the same-present mean using the compositor/front-buffer expected presentation estimate when actual frame timestamps are unavailable. This is a per-present paired received-preview endpoint, not a pairing of an individual PRBS optical target transition to an individual preview frame; the UI labels it as a concurrent ~1 s window. If neither actual nor expected presentation is available, the endpoint is reported unavailable.
7. **Calibration.** Keep adapter USB-transfer/acquisition offset uncorrected until a controlled physical reference or trustworthy adapter clock mapping establishes both its value and uncertainty. Never hard-code a guessed 35–40 ms correction.

## Validation checklist

- Synthetic PAL and NTSC tests cover known delay, noise, baseline drift, unequal black/white levels, slow ramps, flicker, missing rows, opposite-parity stale data and source/decoder restarts.
- [x] Add per-transition second-earliest departure and 90th-percentile settled timing, with robust local baseline/plateau estimates and MAD quality flags.
- [x] Add synthetic PAL/NTSC slow-ramp, low-SNR and flicker/unstable-plateau warning fixtures (execution pending).
- [x] Verify paired average uses first/full values from the same transition and stays between its endpoints (execution pending).
- [x] Add PAL/NTSC slow-ramp assertions that departure is present and settled occurs after departure (execution pending).
- [x] Add an explicit synthetic multiple-crossing assertion for the flicker warning (execution pending).
- [x] Add a synthetic two-region/different-delay fixture that requires ambiguous-correlation rejection (execution pending).
- [x] Add Android unit tests for emitting-bank deduplication, generation identity, incomplete/non-monotonic timestamps, bounded retention and stage medians (execution pending).
- [x] Add Android unit tests for request→vsync and vsync→present ordering, including zero-duration and invalid timestamp sequences (execution pending).
- [x] Preserve same-present top/bottom received-preview ages and export their per-present mean and p95 for actual display timestamps and compositor/front-buffer estimates (execution pending).
- [ ] Run native CMake/CTest, sanitizers, Android unit/instrumentation tests and exact-head CI on the final head.
- Hardware calibration procedure: [optical latency calibration protocol](optical-latency-calibration-protocol.md). The high-speed-camera and adapter-clock measurements require physical equipment/instrumentation and remain blocked until available.
- Hardware acceptance: repeat the same physical start/end boundary with a high-speed camera and report uncertainty. Software tests do not establish panel-photon accuracy.

## Current status

This implementation adds opt-in host-pipeline timestamp propagation and diagnostic JSON data. That instrumentation is diagnostic only; it does not yet calibrate absolute source acquisition offset or pair a particular optical transition with its received-preview presentation time. The paired average, deduplicated host-stage summaries, target request-to-vsync/vsync-to-present breakdown and local transition characterization are implemented. The final optical result also snapshots the existing native EGL display-timing window for received SurfaceView frames: display-reported shown top/bottom ages when available, otherwise compositor/front-buffer estimates, explicitly labelled as a concurrent ~1 s aggregation window; top and bottom ages are paired within each individual present before aggregation. Bank sequence × samples-per-bank and host bank-callback timestamps are fit over up to 256 unique banks to estimate relative source sample-rate drift (ppm from the declared sample rate) and residual MAD. `BankMeta::end_us` is not treated as an absolute clock: it is a chip-side relative interval. USB callback/transport jitter remains in the fit residuals, and no absolute acquisition offset is inferred or corrected. For each responsive row the analyzer estimates local pre-transition baseline and post-transition plateau using medians, estimates noise with MAD, detects first departure at max(3×baseline MAD, 10% contrast), and detects settling at 90% of local contrast. Per-transition departure uses the second-earliest row; settled timing uses the 90th-percentile row. It exports baseline MAD, plateau MAD, contrast, departure and settled timings, plus low-SNR, unstable-plateau, repeated-midpoint-crossing and slow-ramp warnings to the Android UI. A departure-to-90%-settled interval over 20 ms is flagged as a slow transition; this is a quality warning, not a latency correction. Repeated crossings are detected with hysteresis around the midpoint to identify flicker/edge recrossing. Synthetic tests now cover PAL/NTSC slow ramps, low-SNR warnings and 10 Hz luminance flicker with an explicit multiple-crossing assertion; execution is still pending. Android unit tests now cover host-stage deduplication/aggregation and request→vsync→present timestamp arithmetic; execution is still pending. Same-present received-preview display timing is now exported as a paired mean and p95 (actual EGL display-present time where available, otherwise a clearly labelled compositor/front-buffer estimate). A one-to-one pairing between each PRBS target transition and a particular received preview frame remains outstanding because the two pipelines do not currently share a transition/frame correlation identity. Absolute source-clock offset calibration also remains outstanding: `BankMeta::end_us` is a relative chip interval and the host callback-derived sample-time estimate has no calibrated acquisition epoch. Physical bench validation remains outstanding. This document deliberately records those boundaries rather than claiming the discrepancy is fixed.
