# LAT-001 — optical latency implementation notes

## Current slice: decoded-raster measurement primitive

This branch adds a native tracker for a fixed, caller-selected target ROI. It consumes existing decoder RGBX frame data and first/last source line timestamps. It reports:
- first reliably changed pixel region, with **line-quantized timing** because the current frame callback exposes first/last line timestamps, not per-horizontal-pixel timestamps;
- full target ROI completion only after every configured ROI row has been observed to contain a contiguous run of pixels that changed into the new target state.

The ROI is supplied in decoded-frame pixel coordinates. The baseline frame dimensions are latched at begin(); observations with a changed width or height are ignored rather than reinterpreting the ROI against a different row stride. The caller must snapshot a decoded frame before the target transition and pass that baseline, with a monotonic timestamp from the same clock domain, to begin(). The tracker compares individual ROI pixels against this baseline; pixels already in the requested target state cannot trigger a false first-change or count toward row completion. The row bitmap and baseline mask are allocated once in construction and reused by begin()/observe(). Full-frame completion time is the latest timestamp among all confirmed ROI rows, independent of callback delivery order.

The tracker does not auto-detect a target, present the diagnostic UI, or claim a full optical-loopback result. It rejects pre-transition/out-of-window observations, invalid timestamps, generation changes and isolated bright/dark noise runs.

## Integration still required

The Android app currently has one native Screen rendering to the activity SurfaceView. The decoder Frame includes RGBX pixels, strip row bounds, and first/last source line times. This supports line-quantized raster analysis, not true horizontal pixel timing. CompletedLine exposes row pixels and source/completion time estimates, but no Android optical-test UI currently feeds this tracker.

Next:
1. Add cancellable Android diagnostic presentation: large black/white target, conservative pseudo-random transitions timestamped at the display frame boundary, and a small native live preview inset.
2. Connect target ROI selection/alignment and decoder Frame callback to this tracker; retain a pre-transition baseline frame without changing normal rendering.
3. Validate PAL/NTSC line-time interpolation and uncertainty; retain line-quantized labeling unless a per-pixel time model is validated.
4. Add repeated-transition correlation, median/spread/confidence, lifecycle restoration and source-loss handling.
5. Validate synthetic PAL/NTSC raster sequences and physical hardware; do not claim measured glass-to-glass latency from this primitive alone.

No third-party source or algorithm is copied in this slice.


## Second slice: deterministic sequence and bounded summaries

The branch now also includes a deterministic xorshift32 transition scheduler and fixed-capacity latency sample summaries. The scheduler emits reproducible PRBS black/white states with jittered hold intervals and an explicit `changed` flag (a repeated state is a dwell, not a new presentation event); its configuration rejects a minimum hold shorter than the requested maximum transition-rate period. The default is capped at 8 scheduled state steps per second, so actual target transitions can only be slower. It intentionally does not timestamp transitions itself: Android must supply the actual monotonic display-presentation timestamp, not the scheduled deadline or wall clock.

The sample accumulator is fixed-capacity (64 samples by default), rejects negative/non-finite/out-of-range values and refuses overflow. It reports median, median absolute deviation and a normal-equivalent robust spread (2.96 × MAD). First-pixel and full-frame metrics must use separate accumulators. This spread is descriptive, not a confidence interval; a confidence/quality value still requires the optical correlation stage to validate target visibility, sequence match, timestamp freshness and ambiguity.

Native tests cover deterministic replay, varied transition intervals, the conservative rate bound, invalid configuration, outlier-resistant median/MAD and bounded sample storage. The new scheduler/statistics primitives do not yet constitute a complete measurement or Android workflow.


## Third slice: bounded sequence correlation

The native correlation primitive now compares timestamped decoded ROI state observations against the actual presentation-timestamped PRBS transition history over a bounded delay window. It evaluates a fixed delay grid, uses the same observation population for every candidate delay, and requires both a minimum agreement score and a distinct non-neighbouring peak. Repeating/periodic patterns that produce equally good delay candidates are reported as ambiguous rather than returning a plausible delay. Missing/dropped frames are omitted; timestamps are never fabricated or interpolated.

The correlator uses fixed arrays (128 transitions and 512 observations by default), rejects non-monotonic timestamps and repeated-state "transitions", and performs no allocation in add/evaluate. Use two independent instances with the same emitted transition history: one for first-pixel ROI state observations and one for full-ROI state observations. The result exposes agreement and peak margin as quality diagnostics, not a statistical confidence interval. A caller must still validate target visibility, ROI alignment, timestamp semantics, source generation and the observation's first-pixel/full-ROI meaning before adding samples.

Synthetic tests cover a known injected delay with jittered PRBS dwell intervals, dropped callbacks, sparse classification noise, constant/no-target feedback, periodic ambiguity, invalid ordering and bounded storage. This is a reusable native correlation core, not Android UI integration or a physical latency claim.
