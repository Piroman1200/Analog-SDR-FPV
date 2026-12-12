# Fusion timestamp and source-delay calibration contract

This document defines what FUS-008 timestamps mean and what a clock calibration does. It is a software contract, not evidence that two physical receiver channels have been calibrated.

## Timestamp fields

Each `CompletedLine` carries two distinct estimates:

- `source_line_time_estimate` (`FusionLineRecord::source_time_s`) is the decoder's tracked estimate of the origin time of the source video line. It is derived from the decoder's sample/line grid; it is not a measured camera exposure time, RF arrival time, or exact horizontal-sync edge.
- `row_completion_time_estimate` (`FusionLineRecord::completion_time_s`) is the newest input-sample time used to complete that output row, using the same convention as the decoder's `LineTimes`. It can be later than the source-line origin because of row construction, comb processing, and decoder scheduling.

Pair correspondence and line skew use source-line origin estimates. Queue freshness and fallback age use row-completion estimates. These meanings must not be interchanged.

## Clock mapping

`FusionClockCalibration` maps A's source-line timestamp into B's timestamp domain:

```
tA_in_B = tA + offset_s + (tA - reference_s) * drift_ppm * 1e-6
```

The offset is an effective relative offset. It includes the difference between timestamp epochs and any stable, repeatable per-path delay that the calibration procedure cannot distinguish from that epoch offset. The drift term models the relative clock-rate error over the fit interval. The uncertainty must bound residual fit error plus known uncertainty in timestamp extraction and any independently measured path-delay correction. A zero uncertainty must not be used merely because no measurement is available.

## Delay sources and limitations

The current native record does not independently measure or decompose:
- RF/demodulator group delay;
- USB buffering and transport jitter;
- decoder line-grid/PLL origin error;
- comb-row or other row-completion delay;
- callback scheduling delay.

The source-line timestamp is intentionally an origin estimate; the completion timestamp carries the later row-ready time. Stable differential delay that affects source-line origin is absorbed into the effective offset only when the calibration observations contain the same scene content and are sufficiently distributed in time. Variable delay/jitter is not absorbed as a fixed offset; it must appear in the uncertainty/residuals or cause lock rejection.

Therefore the calibration result is a relative alignment of decoder timestamp domains for row correspondence. It is not a measurement of absolute RF-to-pixel latency and must not be described as one.

## Required calibration evidence

Before live fusion is enabled on hardware, record for each source:
1. timestamp field and exact clock domain;
2. decoder/build and receiver configuration;
3. any known fixed group-delay correction and its independent source;
4. measured relative offset, drift, residual RMS/max, observation span and uncertainty;
5. observed pair skew distribution under steady video, channel changes, dropped USB transfers and decoder reacquisition.

If a source's timestamp semantics or fixed delay is unknown, the calibration must be marked untrusted and fusion must fall back to a single valid source. Do not silently assume shared clocks or equal group delay.

## Implementation boundary

The current FUS-008 runtime accepts an explicit `FusionClockCalibration`; the caller owns its provenance and uncertainty. The native tests validate bounded arithmetic, synthetic offset/drift, stale/future rejection, mismatched rows and deterministic fallback. They do not validate the physical delay of a receiver or prove that two independent channels exist on a particular USB adapter.
