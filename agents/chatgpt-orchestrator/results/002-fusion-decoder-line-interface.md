# FUS-001 — Decoder sync and completed-line interface audit

- **TASK ID:** FUS-001
- **STATUS:** COMPLETE (source audit and interface design; implementation intentionally not included)
- **Baseline:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **Branch:** `orchestrator/fus-001`
- **Scope:** Read-only audit. No application source or tests were changed.

## FINDINGS

### 1. Synchronisation is already decoder-local

The existing code has the required separation point:

- `FrontEnd` constructs one `Decoder` in its constructor; `FrontEnd::decode()` feeds that decoder. The public header documents that `feed()` and callbacks are single-threaded on the caller's thread. See `native/dsp/video.cpp:41-47, 875-881` and `native/dsp/video.h:4-7, 142-159`.
- Each `Decoder` instance owns its own sample counter and line grid (`n`, `T`, `line_start`, `line_idx`), field state (`cur_field`, `field_line0`), stream epoch, `FieldRhythm rhythm`, `LineHold hold`, and `VertSync vert`. See `native/dsp/video.cpp:132-184, 210-217`.
- Horizontal tracking is performed by `track()` / `on_hsync()`; a missing pulse freewheels, while a run of off-grid pulses can re-phase the grid. See `native/dsp/video.cpp:236-280, 763-873`.
- `close_line()` calls the independent `VertSync::line()`, passes detected field starts to `FieldRhythm`, and uses `FieldRhythm::overdue()` for vertical flywheel field starts. See `native/dsp/video.cpp:638-685, 688-705`, `native/dsp/vert_sync.cpp:8-35`, and `native/dsp/field_rhythm.h:21-60`.
- `LineHold` owns the weak-signal fold/holdover state and returns a next line position and possible re-phase. See `native/dsp/line_hold.h:72-80, 116-125` and `native/dsp/video.cpp:707-735`.

**Conclusion:** create one `FrontEnd` / `Decoder` instance per physical receiver. The existing per-instance horizontal tracking, vertical tracking, and field rhythm remain authoritative. Do not add a fusion-level flywheel or share PLL corrections between receivers.

The current `Radio` is still a one-adapter runtime: `radio.h` describes one RTL8812BU, and `new_front_end()` constructs one `FrontEnd` for the watched stream (`native/radio/radio.h:1-4, 144-159`; `native/radio/radio.cpp:515-525`). Multi-adapter ownership is tracked in PR #26, not evidence that decoder state is global.

### 2. Current output boundary is frame/strip, not completed line

The public API is `FrameSink = std::function<void(const Frame&)>`. A `Frame` describes a whole RGBX image plus the changed vertical interval `[y0,y1)`; its pixel pointer is valid only during the callback. With strips enabled, the decoder emits successive strips, not individual rows. See `native/dsp/video.h:21-42, 75-87, 126-137`.

The decoder's row path is:

1. `render_line()` builds `LineInfo` with the decoder-local sample coordinate `ls`, field-relative picture row `k`, field parity `field`, and optional per-line sync levels (`own`). See `native/dsp/video.cpp:524-538` and `native/dsp/line_draw.h:18-30`.
2. Without comb filtering, `notch_line()` decodes the burst, draws directly into `field_row(k)`, then calls `row_drawn(k)`. See `native/dsp/video.cpp:540-546`.
3. With comb filtering, `comb_line()` passes every line (including non-picture lines) through `LineSeparator`. The separator draws the row `lag()` lines behind only when it has the required neighbours. `lag()` is one for NTSC and two for PAL. See `native/dsp/video.cpp:548-558`, `native/dsp/line_separator.h:50-78`, and `native/dsp/line_separator.cpp:270-295`.
4. Only after the row is final does `row_drawn(k)` update row timing and potentially emit a strip. See `native/dsp/video.cpp:581-605`.

The comb path therefore cannot publish the just-ended input line immediately. Its final pixels become available after the corresponding `LineSeparator::draw()` succeeds. The existing code deliberately feeds non-picture lines to `sep.pass()` so the final picture rows are drained at the end of the field (`video.cpp:548-558`).

### 3. Existing line metadata is insufficient for cross-receiver matching

Available decoder-local information:

- `LineInfo`: `ls`, picture row `k`, field parity `field`, optional own sync levels, and burst-derived colour information (`native/dsp/line_draw.h:18-30`).
- `LineSeparator::Place`: field parity, picture row, and `stream_epoch`; the epoch prevents combing across a discontinuity (`native/dsp/line_separator.h:43-50`).
- `DecoderStats`: aggregate acquisition/loss, recent lock fraction, line period, field count, sync SNR, colour/burst error, holdover, grid and field origin (`native/dsp/video.h:45-73`).
- `LineTimes`: only first/last timestamps for the rows in a frame/strip (`native/dsp/video.h:21-27`).

Not present in the current line callback/API:

- a monotonically increasing field sequence identifier (the current `field` is parity 0/1, not a unique field number);
- an explicit decoder-instance generation and input-stream generation/discontinuity token. `stream_epoch` changes on decoder re-phase, but a decoder can be recreated or input can be interrupted/restarted without providing a globally unique identity for queued observations;
- a timestamp or source-sample coordinate carried through `LineSeparator::Place`;
- a per-line completion callback or explicit row-buffer lease;
- a cross-receiver line/field identity (and none should be inferred from local `line_idx` values).

Do not compare independent `line_idx`, `field_line0`, `field`, or `stream_epoch` values as if they were shared counters. Those are local decoder coordinates.

### 4. Timestamp caveat

Each decode block supplies `t_end`, the steady-clock time at which its last discriminator sample was taken. The decoder records `blk_end` and `blk_t` in `push_block()`. At row finalisation, `row_drawn()` records `blk_t - (blk_end - n) / fs` in `row_t[k]`. See `native/dsp/video.cpp:107-110, 147-149, 581-590`.

That existing value is a useful **decoder-time / latest-sample-at-draw** timestamp. It is not necessarily the timestamp of the original line's hsync or active-video origin, especially when the comb separator delays final drawing by one/two lines. A new line interface intended for cross-channel registration should preserve source-line timing from the original `render_line()` event and carry it through the comb separator, rather than timestamping only when the delayed row is painted.

`blk_end` is the exclusive end sample coordinate (`n + cnt`), while `blk_t` is the time at which the block's last sample (`blk_end - 1`) was taken. If `ls` is expressed in the same sample-coordinate system, the candidate mapping is therefore:

`t_hsync = blk_t - ((blk_end - 1) - ls) / fs`

where `fs` is that decoder's discriminator sample rate. This corrects the one-sample convention error in the earlier expression. `LineInfo::ls` is the tracked line-grid coordinate: it is PLL-smoothed and may be extrapolated during holdover; it is not necessarily the raw measured hsync edge. The timestamp must therefore be labelled as a **tracked line-origin estimate**, not a direct edge timestamp. The active-video origin is separately offset by `VideoStd::window.start_us` (`native/dsp/video_std.h:8-13, 16-22`).

There is also a known fixed digital pipeline delay between the raw-IQ timestamp and the discriminator samples being timestamped by the decoder. `Radio::on_bank()` derives `t_sampled` from the last raw IQ sample (`native/radio/radio.cpp:175-179`), and `demod_for_decoder()` passes it to `FrontEnd::decode()` (`native/radio/radio.cpp:678-704`). The default 40 MS/s path adds 11 raw-input-sample halfband-decimator group delay (0.275 us) plus 11 discriminator-sample `ChannelFilter` delay at 20 MS/s (0.55 us), approximately 0.825 us total. At 20 MS/s input, the `ChannelFilter` delay is approximately 0.55 us. `ChannelFilter::run()` preserves its history delay even when filter width is zero (`native/dsp/channel_filter.h:29-30`, `native/dsp/channel_filter.cpp:87-100`). These are known implementation delays, distinct from unknown RF/analog-chain delay. A registration implementation must either correct `t_end` to the last discriminator sample or carry the selected path/rate's known delay and include both 20 and 40 MS/s replay cases. A constant delay can be absorbed into a relative offset only while the path and sample rate remain unchanged; reconfiguration requires recalibration.

The discriminator's sample-time convention adds one more fixed offset. In `FrontEnd::demod()`, each output `d[j]` is calculated from the phase difference between adjacent filtered IQ samples, `yr[j]` and `yr[j-1]` (`native/dsp/demod.cpp`, discriminator loop). That frequency estimate describes the interval between those two sample instants, so its natural physical timestamp is the interval midpoint, 0.5 discriminator-sample before the newer sample. The decoder's integer sample coordinate labels the output by the newer/end sample index; therefore, when mapping a decoder coordinate back to host time, subtract an additional `0.5 / fs_demod` from the end-sample mapping. At the 20 MS/s discriminator rate used by both supported input paths, this is 25 ns. Equivalently:

`t_line = t_last_discriminator_sample - (((blk_end - 1) - ls) + 0.5) / fs_demod - t_pipeline`

Here `t_pipeline` is the known raw-IQ-to-discriminator group delay above (0.55 us at 20 MS/s input, approximately 0.825 us at 40 MS/s input). This midpoint term is a DSP timestamp convention, not an extra filter group delay; do not fold it into the 23-tap filter delay. If a future implementation deliberately defines discriminator sample coordinates at interval midpoints instead, it must remove the explicit 0.5-sample correction and document that alternate convention consistently. Replay tests at both input rates should verify the complete mapping, including this 25 ns term.

Verify the indexing, fractional-coordinate handling and DSP-delay correction against replay traces before treating the estimate as calibrated; the current code does not prove cross-device timestamp accuracy.

## RECOMMENDED ADDITIVE INTERFACE

### Callback placement

Add an optional completed-line callback alongside the existing `FrameSink`; keep the current frame/strip API unchanged.

- **No-comb path:** invoke after `drawer.draw()` has written the field row.
- **Comb path:** invoke only after `sep.draw()` returns true and the final row has been written.
- Route both paths through one finalisation point (conceptually a `completed_line(row, metadata)` helper) immediately before the existing row/strip bookkeeping.
- Keep the callback synchronous on the owning decoder thread. Document that the pixel pointer is borrowed and valid only for the callback duration, matching the existing `Frame` lifetime rule. A consumer that needs to wait for another receiver must copy the row into its own bounded per-source line slot before returning; it must not retain a pointer into `fieldA`/`fieldB`.
- The callback is optional and disabled by default. The existing `FrameSink` path and single-receiver behaviour must remain byte-identical when it is absent.

### Proposed line record

The minimum useful record should carry:

| Field | Purpose | Source / status |
|---|---|---|
| `pixels`, `width`, `pixel_format` | Borrowed RGBX8888 row | Existing `field_row(k)`; format documented in `Frame` |
| `standard` | PAL or NTSC cadence | Existing `std_` |
| `field_parity` | Odd/even field | Existing `cur_field` |
| `field_sequence` | Unique monotonically increasing field ID per decoder | **New**; increment in `start_field()` |
| `picture_row` | Row within field picture window | Existing `LineInfo::k` |
| `decoder_line_index` | Decoder-local line counter for diagnostics only | Existing `line_idx`; never a cross-channel key |
| `stream_epoch` | Decoder's existing re-phase/discontinuity generation | Existing `stream_epoch`; not sufficient by itself to identify every input gap or decoder recreation |
| `line_grid_sample`, `active_start_sample` | Decoder-local tracked-grid sample coordinate and derived active-window coordinate | Existing `LineInfo::ls`; it is PLL-smoothed / holdover-capable, not necessarily a raw edge |
| `source_line_time_estimate` | Host steady-clock estimate associated with the tracked line-grid origin | **New**; derive using the exclusive-end / last-sample convention above; preserve through comb delay |
| `hsync_locked`, `holdover` | Lock/holdover state at the original line event | Capture the event's `locked` result and `hold.holding()` state when `render_line()` creates the line metadata; do not read mutable decoder state later at delayed draw time |
| `colour_valid` | Whether the line has usable decoded colour | Existing `LineColour::on` result from `colour()`; the comb path must carry it with the delayed line |

Do not invent a scalar per-line confidence from aggregate `DecoderStats`. Expose the facts above first; a later quality-scoring task can combine explicitly available per-line observations and aggregate diagnostics with documented freshness.

### Buffer ownership and concurrency

- Callback row memory is borrowed; never retain it after callback return.
- The callback executes on the decoder's caller thread. Separate receiver decoders may call concurrently, so a shared fusion coordinator must be thread-safe.
- For asynchronous cross-channel matching, copy into fixed-capacity per-receiver line slots/rings with explicit ownership. Bound queue depth and define stale-line eviction; do not allow a slow receiver to block the decoder indefinitely.
- Do not add a full-frame copy or frame wait. Fusion should consume completed rows/regions and retain only the small number of pending lines needed for correspondence.
- Keep fusion downstream: no line phase, period, field start, or holdover correction may be written back into `FrontEnd`, `Decoder`, `LineHold`, `VertSync`, or `FieldRhythm`.

## IMPLEMENTATION ORDER / HANDOFF

1. **FUS-001 (this task):** accept the line-record contract and callback location. No application code changed in this PR.
2. **FUS-002 (PR #25):** design line/field correspondence and drift tracking using timestamps plus standard/parity/field-relative row. Do not match on local counters. Keep line identity and horizontal active-video registration as separate estimates.
3. **FUS-003 (PR #33):** define region quality scoring and switching only after the metadata contract is accepted.
4. **RT-001 (PR #26):** instantiate and supervise one independent `FrontEnd` per physical receiver; the current `Radio` is single-adapter and needs a separate runtime design.

## TESTS

- Source audit only; no build or runtime tests were run.
- No application source was modified.
- Required follow-up tests before implementation is accepted:
  - prove the optional callback is byte-neutral when disabled;
  - verify callback ordering in comb-off and comb-on modes;
  - verify NTSC one-line and PAL two-line comb delays;
  - verify the final active picture row is delivered before field rollover;
  - verify a stream epoch change never combines rows across a discontinuity;
  - verify two decoder instances can lose/reacquire sync independently;
  - replay PAL/NTSC recordings with dropped blocks, holdover, re-phase and field-start recovery;
  - verify callback buffer use-after-return is prevented by the consumer's bounded copy/slot ownership.

## CONCERNS

- The exact callback API and row-buffer ownership should be reviewed before implementation; this report proposes a contract, not an ABI.
- Source timestamps are estimates mapped from the supplied block end time. Accuracy and inter-adapter skew require measurement on replay/hardware.
- `LineSeparator::Place` currently stores parity/row/epoch only. The comb path must preserve the new field sequence and source timestamp with the delayed line.
- A per-line callback must not silently add blocking work to the decoder thread. Queue-full behaviour must be explicit and measured.
- No Pi 5 or multi-dongle tests are claimed.

## HANDOFF

Reviewer: independently verify the cited source paths/line ranges, the delayed comb-row lifecycle, the timestamp interpretation, and the proposed callback/ownership contract. In particular, check that field rollover drains the final active picture row before the next field is begun. Do not approve implementation until those points are resolved.


## REVIEW CORRECTIONS — 2026-12-09

This revision resolves the initial independent-review findings and supersedes the corresponding earlier wording above:

1. **Line origin semantics:** `LineInfo::ls` is the tracked decoder line grid (PLL-smoothed and holdover-capable), not a guaranteed raw hsync edge. The API must name it accordingly and label its timestamp as an estimate.
2. **Sample indexing:** `blk_end = n + cnt` is exclusive, but `blk_t` timestamps the last sample at `blk_end - 1`. The candidate coordinate mapping uses `((blk_end - 1) - ls) / fs`; this remains subject to replay verification.
3. **Event-time metadata:** lock/holdover and burst/colour validity must be captured at the original line event and stored with the line/comb placement record. Delayed comb rendering must not read live decoder state for an earlier line.
4. **Generation identity:** add decoder-instance and input-stream generation tokens in addition to the existing re-phase `stream_epoch`. Local field sequence remains local to one decoder instance.
5. **No calibrated confidence:** the record exposes observations and validity, not a fabricated scalar confidence or an assumed cross-device timestamp accuracy.

The exact callback ABI remains a proposal. This report is still design-only; no application source, build or test was changed by this correction.

## FOLLOW-UP SOURCE AUDIT — FINAL-ROW HANDOFF DETAILS (2026-12-09)

A second pass over native/dsp/video.cpp, native/dsp/line_separator.h and native/dsp/line_separator.cpp confirms the common completion point and exposes a specific metadata propagation requirement.

### Existing completion path

- **Notch path:** notch_line() calls drawer.draw(field_row(l.k), ...) and then row_drawn(l.k). The original LineInfo l is still in scope, and l.colour was populated immediately before drawing.
- **Comb path:** comb_line() stores {field, k, stream_epoch} in LineSeparator::Place; sep.take() and sep.refer(colour(...)) process the current line. sep.draw() returns the delayed middle row only after the required NTSC/PAL neighbour is present. LineSeparator::draw() has the delayed row's mid.at and mid.col available, but its current API returns only bool.
- Both paths converge at row_drawn(k). It is a suitable completion notification point, but it does not currently receive the delayed row's original metadata.

### Required narrow API adjustment

Do not reconstruct the comb row's metadata from current decoder state in comb_line(). Extend the separator draw result (e.g. an output Place/completed-line record populated from mid.at) so the caller receives the identity and metadata of the exact row whose pixels were written. Extend Place or the retained line record with the original line's captured observations, at minimum:

- tracked line-grid sample coordinate (l.ls);
- field/parity and field-relative picture row;
- stream epoch, plus owner-supplied decoder-instance and input-stream generations;
- hsync-locked and holdover-at-line-event flags;
- source-line time estimate and timestamp-validity state;
- line-local colour/burst validity and PAL V-switch metadata (and any colour phase/quality observation the selector actually consumes).

For the notch path, pass the same completed-line record from LineInfo to the shared handoff. For the comb path, return the retained record for mid from LineSeparator::draw. The common handoff should receive (completed row pixels, completed row metadata) together, before any subsequent field/row can overwrite the backing storage.

### Important timing clarification

The existing row_drawn() timestamp is a **row-completion / newest-sample-used** timestamp, used by LineTimes; it is not the tracked line-origin time. Keep both values. The line-origin estimate is tied to l.ls and the block timestamp convention already corrected above. The callback-arrival time, if useful for profiling, is a third separate measurement and must not enter cross-channel source-time registration.

### Regression implications

A callback test must assert the returned Place/metadata identifies the delayed middle row, not the newest comb input row:
- NTSC: delayed middle row is one field row behind the newest row;
- PAL: delayed middle row is two field rows behind the newest row;
- field rollover and sep.forget() must not emit stale rows across the field/epoch boundary;
- invalid/missing sample-ring data may still produce a completed black/grey row; metadata validity must distinguish this from a valid colour row;
- callback disabled: existing FrameSink pixels, strip boundaries and LineTimes remain unchanged.

This is still a source-audit/design update. No application source or tests were modified.
