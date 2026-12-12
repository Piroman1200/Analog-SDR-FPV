# FUS-002 — Cross-channel line registration and drift tracking

- **TASK ID:** FUS-002
- **STATUS:** PARTIAL — design proposal prepared; implementation and numerical gates remain blocked on FUS-001 review and replay measurements.
- **Baseline:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **Branch:** `orchestrator/fus-002`
- **Prerequisite:** FUS-001 source audit is submitted for independent review in PR #24. This document treats its completed-line callback and metadata as a proposed contract, not an accepted API.
- **Scope:** Design only. No application source changes.

## 1. Design constraints

1. Each physical receiver owns its own `FrontEnd` and `Decoder`, including horizontal line tracking, vertical sync, field rhythm, and holdover.
2. Registration consumes completed decoded-line observations. It never writes phase, period, field-start, or holdover corrections back into a decoder.
3. Do not equate receiver-local `line_idx`, `field_line0`, field parity, or `stream_epoch` values between channels.
4. Do not assume coherent RF, shared sample clocks, equal USB delivery latency, or equal decoder processing latency.
5. Keep line/field correspondence separate from horizontal active-video registration.
6. Retain only bounded line history. Do not wait for or buffer complete frames.

The current decoder already has local sample coordinates, field-relative picture rows, PAL/NTSC standard, field parity and stream epoch. `LineSeparator::Place` uses field/row/epoch locally to protect its own comb operation; those values are not global IDs (`native/dsp/video.cpp:132-184, 524-558`; `native/dsp/line_separator.h:43-50`).

## 2. Timestamp and coordinate model

### Existing timing path

- `Radio::on_bank()` estimates when the last sample in a USB bank was taken by subtracting the adapter-reported `m.end_us` from the host steady clock (`native/radio/radio.cpp:175-179`).
- `handle_watch()` passes that bank timestamp to `demod_for_decoder()`; `DemodBlock::t_sampled` is carried to `FrontEnd::decode()` as `t_end` (`native/radio/radio.cpp:602-634, 676-685`; `native/radio/decode_queue.h:15-22`).
- `FrontEnd::decode()` passes the timestamp into `Decoder::push_block()`, which stores `blk_end` and `blk_t` (`native/dsp/video.h:153-159`; `native/dsp/video.cpp:107-110, 147-149`).
- Current `LineTimes` are generated when a row is drawn. In comb mode that can be one NTSC line or two PAL lines after the original line event. FUS-001 therefore proposes carrying the original line timing through `LineSeparator`, rather than treating row-paint time as source-line time (`native/dsp/video.cpp:548-558, 581-613`; `native/dsp/line_separator.cpp:270-295`).

### Proposed line observation

Each completed-line callback should publish:

- decoder-local `stream_epoch`;
- monotonically increasing `field_sequence` (new field ID per decoder), plus `field_parity`;
- `standard` (PAL/NTSC) and `picture_row` within the active picture window;
- local `decoder_line_index` and `hsync_sample` for diagnostics only;
- source hsync timestamp estimate on host steady clock;
- active-video origin estimate and pixel-grid scale;
- direct-lock / holdover flags and colour-valid flag;
- explicit timestamp uncertainty and validity state.

Use the FUS-001 timestamp mapping as a candidate, not a calibrated fact:

`t_hsync_i = blk_t_i - ((blk_end_i - 1) - ls_i) / fs_i`

where `ls_i` is the decoder-local tracked line-grid sample coordinate and `fs_i` is that decoder's discriminator sample rate. `blk_end_i` is the exclusive end sample coordinate, while `blk_t_i` is the time of sample `blk_end_i - 1`; the subtraction by one is therefore required. `ls_i` is PLL-smoothed and may be extrapolated during holdover, so this is a tracked line-origin estimate, not a measured hsync edge. The active-video origin is separately offset by `VideoStd::window.start_us` (`native/dsp/video_std.h:8-13, 16-22`). Validate fractional-coordinate handling and the mapping against deterministic replay before selecting thresholds.

The timestamp represents an estimate of source sampling time, not callback arrival time. Decoder completion time should be recorded separately if needed for latency instrumentation. Do not mix capture-time and callback-time measurements in the same estimator.

The current timestamp path begins at `DemodBlock::t_sampled`, which represents the last raw-IQ sample time. The discriminator stream is delayed by known digital filter group delay before `ls` is measured: at 20 MS/s, the 23-tap channel filter contributes approximately 0.55 µs; at 40 MS/s, the 23-tap halfband decimator contributes approximately 0.275 µs and the channel filter another 0.55 µs, approximately 0.825 µs total. This is a known path-dependent offset, not a measured RF/analog-chain delay. A constant offset can be absorbed into the relative `beta` only while the sample-rate/demodulation path is unchanged. A change between 20 and 40 MS/s must invalidate or recalibrate the affected timestamp mapping. Confirm these values against the active DSP implementation and deterministic replay before using them as calibrated timing corrections.

## 3. Stage A — line and field correspondence

### Per-source state

Maintain independent state per decoder:

- current epoch; reset pending correspondence on epoch change;
- standard and expected line/field cadence;
- most recently observed field sequence, parity and picture row;
- hsync timestamp history and lock/holdover state;
- last accepted line timestamp and uncertainty.

A field sequence is local to one decoder. It exists to distinguish repeated fields from one another; it is not compared numerically across receivers.

### Establishing correspondence

1. **Standard gate:** only compare sources that agree on PAL/NTSC. A standard change invalidates the current pair model and pending line matches.
2. **Field-start evidence:** use timestamped field-boundary observations, parity and expected alternating-field cadence to maintain candidate field associations. Initial parity/acquisition history may leave more than one plausible pairing; preserve all still-plausible candidates (or mark the association unresolved) until successive observed field boundaries and row transitions disambiguate them. Do not collapse ambiguity using local field-sequence values, parity alone, or nearest timestamps alone; do not accept one isolated coincidence.
3. **Picture-row correspondence:** once a field pair is associated, match active picture rows by their field-relative `picture_row`, with parity and standard still checked.
4. **Timestamp gate:** require the candidate row's hsync time to fall within the current predicted inter-source timing envelope. The envelope is learned from observations and must include measured timestamp jitter, receiver-path delay and estimator uncertainty.
5. **Continuity gate:** reject matches that cross either source's `stream_epoch`, a field-sequence discontinuity, standard change, or a gap/reacquisition event.
6. **Ambiguity handling:** if multiple field/row pairings fit the envelope, preserve the unresolved candidate set / ambiguous state and do not fuse those rows. Wait for observed transitions and additional evidence, or fall back to one complete source row. Never silently choose the nearest timestamp when field identity remains ambiguous.

This is deliberately not a nearest-timestamp-only matcher: NTSC/PAL field parity, field cadence and row identity provide independent constraints. A local line counter alone is never sufficient.

### Field association state

For each source relative to a chosen timing reference, use a small state machine:

- `UNSYNCED`: no trustworthy field association;
- `CANDIDATE`: one or more possible field pairs are being accumulated;
- `LOCKED`: successive field boundaries and row timestamps agree with one association;
- `HOLDOVER`: expected boundaries are extrapolated temporarily, but confidence decays with age;
- `REACQUIRE`: a contradiction, epoch change, standard change or excessive residual invalidated the prior association.

Transitions and numeric thresholds require deterministic replay tests. Do not choose line-count tolerances or holdover durations from theory alone.

## 4. Stage B — horizontal active-video registration

This stage starts only after a pair of rows has passed Stage A.

Let:

- `t0_i` be source i's estimated active-video origin time for the matched line;
- `tau_px_i` be the time represented by one output pixel for that source, derived from its standard's active-window width and decoded width;
- `x_i` be a pixel coordinate in source i.

For two matched source rows, estimate the time offset:

`delta_t_i = t0_i - t0_ref`

A first-order coordinate transform into the reference grid is:

`x_ref = x_i * (tau_px_i / tau_px_ref) + (t0_i - t0_ref) / tau_px_ref`

This is the general first-order time-coordinate transform: it accounts for both the active-origin offset and a potentially different pixel period in each decoder. The simpler offset-only form is valid only when `tau_px_i == tau_px_ref` (or when the measured difference is negligible over the active width); that assumption must be stated and tested if scale is disabled in an initial implementation. The sign follows by equating estimated capture times: `t0_i + x_i*tau_px_i = t0_ref + x_ref*tau_px_ref`. Verify sign, scale and fractional-pixel rounding with synthetic replay patterns (vertical bars and known horizontal shifts) before implementation.

Important distinctions:

- Field/row correspondence determines **which line** is being compared.
- Hsync/active-origin timing and the pixel transform determine **where within that line** a region belongs.
- A valid row match does not imply zero horizontal offset.
- A common nominal pixel width does not imply equal sampling phase or equal effective analog/video filter delay.

The transform may eventually include a small scale term if measured line-period or pixel-grid differences require it. Start with offset-only registration; add scale only when replay data demonstrates a repeatable residual trend across x.

## 5. Relative drift estimator

For each non-reference source, maintain a slow relative timing model:

`delta_t(t) = beta + gamma * (t - t_ref)`

- `beta`: relative offset at the estimator's reference epoch;
- `gamma`: relative drift rate between timestamp mappings / sample clocks;
- residual distribution: observed jitter and model uncertainty.

Update only from rows that passed Stage A and have direct, trustworthy sync evidence. Use robust filtering or bounded least-squares over a rolling window so one bad line does not move the model. Holdover-only rows may be used for bounded prediction, but not as fresh high-confidence measurements.

The estimator must:
- reject outliers and epoch-crossing samples;
- track uncertainty as well as the point estimate;
- expose age of the last accepted direct observation;
- reset or reinitialise after stream restart, re-phase, standard change or field-association loss;
- avoid feeding `gamma` or `beta` into any decoder PLL.

No numerical update rate, residual threshold, or maximum drift is asserted here. Determine them from recorded multi-receiver data and synthetic drift injection.

## 6. Bounded buffering and scheduling

Use a bounded per-source line ring after the decoder callback. A source line pointer is borrowed only for the callback duration under the proposed FUS-001 contract; a consumer that waits for another receiver must copy the row into owned storage before returning.

For each ring entry retain the row pixels and immutable metadata needed for matching. Keep queue capacity derived from measured maximum end-to-end difference in completed-line callback arrival, not merely source-sample-time or USB-bank skew:

`capacity >= ceil(max_callback_skew / line_period) + safety_margin`

`max_callback_skew` must include source/USB delivery jitter, decoder scheduling delay, and the per-source comb completion lag (one NTSC line / two PAL lines) even though source-line timestamps are carried through that delay. The timestamp model corrects the identity of the source line; it does not make the delayed callback arrive earlier. The actual capacity and margin must be measured on the Android target and capped. A full ring must evict stale unmatched rows or mark that source temporarily unavailable; it must never block a decoder indefinitely.

Scheduler behaviour:

1. Process lines in source-time order, not callback-arrival order.
2. Match only rows accepted by Stage A.
3. Apply Stage B transform to region coordinates.
4. Publish fused regions only while the alignment uncertainty remains inside the empirically validated bound.
5. If one source is late, retain only the bounded number of pending rows; expire them by age.
6. If alignment is ambiguous or a queue overflows, select a complete valid row from one source rather than combining misregistered regions.

This task does not choose the final pixel-region width or quality score; those belong to FUS-003 (#16).

## 7. Holdover, loss and reacquisition

- A decoder's `hold.holding()` and `DecoderStats::holding` indicate local grid holdover, not cross-channel alignment confidence (`native/dsp/line_hold.h:116-125`; `native/dsp/video.h:45-73`).
- A row produced during holdover may still be geometrically predictable, but its source pixels may be poor. Preserve the flag and let the quality selector decide eligibility.
- A source with a new `stream_epoch` invalidates its queued rows and pairwise timing fit. The other receiver's decoder state is untouched.
- If a source misses a line, do not advance its identity by assuming the next callback is the next shared line. Let its own field/row sequence and timestamp recover.
- During holdover, extrapolate only within a bounded age and uncertainty budget. After that, mark the source unregistered.
- Reacquisition requires successive consistent field/row matches and a stable horizontal residual; do not immediately re-enable region mixing on the first returning row.

## 8. Facts, assumptions and unknowns

### Verified in current source

- Decoder line tracking and field tracking are per `Decoder` instance.
- Decoder line/field coordinates are local.
- The current timestamp path uses host `steady_clock` and adapter `m.end_us` to estimate the last bank sample time.
- `LineTimes` are row/strip-level and can reflect delayed row drawing.
- The comb separator carries local field/row/epoch and delays final row output by one NTSC or two PAL lines.

### Assumptions for this design

- The receivers are observing the same transmitted analog video source.
- The host steady clock is common to all receiver instances.
- The adapter-provided `end_us` values are useful estimates of each bank's final sample time after shipping-time correction.

### Unknown / must measure

- Timestamp jitter and bias per adapter, chipset revision, USB controller and sample-rate mode.
- Relative RF/analog-chain group delay and its temperature / tuning dependence.
- Effective active-video origin error between independent decoder instances.
- Long-term sample-clock drift and short-term line timestamp residual distribution.
- Behaviour when different receivers acquire the same source at different field boundaries or one is in holdover.
- Queue capacity and worst-case callback scheduling skew on the target Android device and its single host-facing USB topology.

## 9. Required validation before implementation

1. Generate synthetic PAL and NTSC recordings with known hsync phase, active-video offset, fractional-pixel shift and independent sample-clock ppm offsets.
2. Verify Stage A across arbitrary decoder start offsets, different local line counters and opposite initial field parity.
3. Inject dropped banks, decoder re-phase, missing vertical syncs, holdover, epoch changes and reacquisition.
4. Confirm no match survives a standard change or epoch discontinuity.
5. Measure timestamp residuals across at least two independent physical receivers on the target USB topology.
6. Confirm drift estimator convergence, bounded holdover and correct invalidation after unplug/replug.
7. Measure end-to-end added latency and queue occupancy under 2- and 4-receiver load.
8. Test horizontal transform sign, scale and fractional-pixel behaviour with known synthetic patterns.
9. On the Android target, measure callback skew, queue occupancy and added latency for the initial two logical receiver channels delivered through one host-facing USB device. Treat 4-channel load as later scalability work.
10. Verify the 20/40 MS/s digital group-delay values in replay and prove that sample-rate-path changes invalidate or recalibrate the relative timestamp fit.

## CONCERNS

- FUS-001 PR #24 is awaiting independent review. This design must be revised if its line metadata or callback lifetime contract changes.
- Host steady-clock timestamps are not proof of precise sample-clock synchronisation. Multi-device measurements are mandatory.
- USB transfer arrival and callback scheduling latency must not be mistaken for source sample timing.
- A false row match is more damaging than a temporary whole-source fallback; ambiguous rows must not be fused.
- No numerical tolerance, queue depth, drift limit or latency figure is claimed.
- No application build, replay validation or Android hardware measurement was run for this design. The initial target is one host-facing USB device with two logical channels; a two-dongle test is not the acceptance configuration.

## HANDOFF

Reviewer: independently challenge the field-association model, timestamp mapping, horizontal transform sign, uncertainty handling, and bounded-queue policy. Verify that local decoder counters are never treated as cross-receiver IDs. Implementation remains blocked until FUS-001's callback/metadata contract is accepted and synthetic replay tests establish numeric gates. Initial implementation and measurements target Android, two logical channels, one host-facing USB device; do not make Raspberry Pi 5 or two/four independent USB dongles a prerequisite.


## REVIEW CORRECTIONS — 2026-12-09

This revision resolves the initial independent-review findings:

- Horizontal registration now uses the general pixel-period ratio transform. Offset-only registration is a constrained special case that assumes equal pixel periods and must be justified by measured residuals.
- Field association explicitly preserves unresolved alternatives when acquisition history or initial parity leaves multiple plausible pairings. Local sequence counters and nearest-timestamp selection cannot resolve that ambiguity.
- The source-line timestamp remains distinct from delayed callback/draw-completion time; timestamp uncertainty and validity must travel with the observation.

This remains a design proposal dependent on acceptance of the corrected FUS-001 contract and replay-derived numerical gates. No application source or tests were changed.


## REVIEW CORRECTION — 2026-12-10

The source-line timestamp formula now follows the decoder's exclusive-end / last-sample convention: `blk_t - ((blk_end - 1) - ls) / fs`. The previous expression was one sample early. `ls` is explicitly identified as the PLL-smoothed tracked grid coordinate (and potentially holdover-extrapolated), not a measured hsync edge. The corrected formula fixes indexing only; it does not establish cross-device timestamp calibration or accuracy. Deterministic replay and physical receiver measurements remain required.


## REVIEW CORRECTION — 2026-12-10 (queue and target platform)

- Queue sizing now uses measured end-to-end completed-line callback skew, including comb completion lag, decoder scheduling and receiver/USB delivery jitter. Source-time timestamp correction does not remove callback-arrival delay.
- The acceptance target is aligned with the project: Android host, one host-facing USB device, two independent logical receiver/video channels. A multi-dongle topology is not assumed; 4-channel scaling is deferred.
- The timestamp section records the known digital demodulation group-delay contribution (approximately 0.55 µs at 20 MS/s; approximately 0.825 µs at 40 MS/s), distinguishes it from unknown RF/analog delay, and requires recalibration when the demodulation path changes. Replay confirmation remains mandatory.
