# FUS-003 — Pixel-region selector and colour-safe quality scoring

- **TASK ID:** FUS-003
- **STATUS:** COMPLETE (design only; implementation remains gated on deterministic replay and live timing validation)
- **OWNER:** ChatGPT Reviewer
- **DATE:** 2026-12-09
- **BASE:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **SCOPE:** Select complete decoded RGBX pixels from one receiver per small horizontal region. No waveform fusion, no pixel blending, no application changes.

## 1. Executive conclusion

Use a **hard source selector over registered decoded RGBX pixels**, not an RF/composite-waveform combiner and not an RGB average. First apply hard eligibility gates for source generation, PAL/NTSC standard, field/row correspondence, horizontal registration uncertainty, line validity and colour state. Then rank eligible sources with a low-cost score based on sync confidence, luma noise, clipping, burst/chroma quality and detail. Use temporal stability only as a weak tie-breaker; RSSI alone must never select the picture.

**Four pixels is the best first implementation candidate**, because the decoder writes four RGBX pixels at a time (one 16-byte vector). Keep 2/4/8/16 configurable and compare them on synthetic replay before fixing the size. Four pixels is not a proven optimum.

Whole-pixel copying prevents mixing luma from one receiver with chroma from another, but does not guarantee invisible seams: receiver-specific colour phase, saturation, black/white level, gain and residual horizontal registration can still differ. PAL V-switch parity must match; NTSC burst phase/lock must be stable.

FUS-001 (#24) and FUS-002 (#25) have since been merged. Their design contracts are now recorded on `main`, but merge status is not replay validation: timestamp calibration, live raw-IQ-to-discriminator timing, and implementation of the generation/metadata contract still require deterministic tests. In particular, decoder-local `stream_epoch` alone is not an immediate input-gap token. Keep implementation gates explicit and do not claim calibrated cross-receiver timing until replay and hardware measurements support it.

## 2. Verified decoder output and colour path

### Pixel format

The decoder's public `Frame` is:
- 4 bytes per pixel, **RGBX8888** in memory order R, G, B, X.
- X is written as `0xff`.
- 720 pixels wide; 484 lines for NTSC or 576 lines for PAL.
- `data` points to the whole picture; `y0/y1` identify the lines newly drawn in this callback.
- In strip mode, successive callbacks carry new vertical strips rather than waiting for a full frame.

The pixel conversion in `native/dsp/pixels.h` writes `R,G,B,0xff`. `LineDrawer` converts luma/chroma to RGB before storing pixels. `VideoRenderer` uploads the bytes as `GL_RGBA8` with `GL_RGBA / GL_UNSIGNED_BYTE`.

**Selector consequence:** the output unit is a complete four-byte RGBX pixel. For each region, copy the complete pixel values from exactly one source. Do not average RGB values, blend decoded frames, or try to splice Y from one receiver with U/V from another: the public frame format is already RGBX, not separate Y/U/V planes.

### Where PAL and NTSC colour are handled

The colour path is already demodulated per decoder:
- `BurstLock` follows the colour burst and supplies a per-line `LineColour`.
- `LineColour` contains `on`, `v_switched`, `phase`, `size` and `calm`.
- `LineDrawer::draw_colour()` rotates chroma by the burst reference phase, applies the colour level correction, and converts YUV to RGBX.
- If the burst/colour killer says there is no usable colour, the decoder draws grey RGBX pixels instead.

**PAL:** the PAL burst alternates its V phase by approximately ±45° from line to line. `BurstLock::line()` detects the sign and records `v_switched`; `LineDrawer` uses that flag in its PAL-D U/V averaging. A one-line row/parity mismatch between receivers can therefore select pixels whose V component was decoded under the opposite switch state. Stage-A field/row registration must be correct, and the selector must reject colour switching when PAL V-switch state is inconsistent.

**NTSC:** the burst reference is tracked by a per-line phase/frequency loop; `LineDrawer` rotates chroma by the tracked phase before RGB conversion. There is no PAL-style alternating V switch, but independent decoders can still have different residual burst phase error, colour-killer state, saturation and level. The RGBX pixels are phase-corrected, not guaranteed to be perfectly colour-matched across receivers. Require stable burst lock and test visible hue/saturation seams at source boundaries.

The subcarrier is 3.579545 MHz for NTSC and 4.43361875 MHz for PAL; the decoder's output pixel grid is BT.601 13.5 MHz. That is about 3.77 output pixels per NTSC subcarrier cycle and 3.05 per PAL cycle. These ratios explain why very small region boundaries can expose visible colour differences, but the selector is operating on decoded RGBX pixels: it must not try to align or blend the original analogue subcarrier itself.

**Colour metadata requirement:** `colour_valid` alone is not enough for colour-safe selection. Carry at least the original line's `LineColour.on`, `v_switched`, `phase`, `size` and `calm`. Also expose a per-line burst phase-error/quality value if possible; `BurstLock::err()` exists, while `DecoderStats::burst_err` is an aggregate. Do not compare raw `phase` numbers between independent decoders as if they shared an oscillator; use them as local phase-correction/quality metadata and validate the resulting RGBX with common colour bars.

## 3. Region width comparison

The decoder outputs 720 RGBX pixels per line. Region widths in the task produce:

| Region width | Regions per line | RGBX bytes per region | Alignment / trade-off |
|---:|---:|---:|---|
| 2 px | 360 | 8 B | Finest selection, most decisions; splits the decoder's four-pixel vector store. Most likely to expose tiny colour/gain seams or score noise. |
| 4 px | 180 | 16 B | Exactly one four-pixel / 16-byte vector. Natural first implementation candidate; moderate granularity. |
| 8 px | 90 | 32 B | Two vectors; half as many decisions as 4 px, but coarser source choice. |
| 16 px | 45 | 64 B | Four vectors; lowest overhead, but can miss a small good/bad area and makes larger visible boundaries. |

At approximately 60 NTSC or 50 PAL output updates per second:
- 2 px: about 10.4 million output-region decisions/s;
- 4 px: about 5.2 million/s;
- 8 px: about 2.6 million/s;
- 16 px: about 1.3 million/s.

Those figures are before scoring each candidate source; multiply candidate feature evaluation by the number of receivers. They are simple integer decisions, but the 2-pixel option is the most expensive and least aligned with the decoder's four-pixel stores.

**Recommendation:** implement the selector with a configurable width and benchmark 2/4/8/16. Start with 4 px as the baseline, compare 8 px for CPU reduction, and keep 2 px as a stress case for boundary quality. Do not declare 4 px final until PAL/NTSC colour-bar replay and CPU/latency measurements agree.

## 4. Hard eligibility gates

A source is scored only after it passes all required gates for the output region.

1. **Identity and freshness**
   - Same physical source ID and decoder-instance generation as the pending row context.
   - Same current input-stream generation; no row may cross a receiver bank gap/restart.
   - Same decoder-local comb epoch where required.
   - Row is fresh and within the bounded pending-line age.

2. **Video standard**
   - Same PAL/NTSC standard as the output row.
   - A standard change invalidates pending rows and region hysteresis.

3. **Field and row correspondence**
   - Same associated field and field-relative picture row from FUS-002.
   - Field parity must agree.
   - For PAL colour, the row's V-switch state must be compatible after registration.
   - Do not compare local `field_sequence`, `line_idx` or `stream_epoch` numbers across receivers.

4. **Horizontal registration**
   - The region maps into valid source pixels after FUS-002's horizontal transform.
   - **Initial fractional-pixel policy: integer-coordinate selection only.** Map each output pixel to the nearest integer source coordinate using the estimated transform; copy that source's complete RGBX pixel without interpolation. Record the signed fractional residual for the region/row and admit it only when the residual and its uncertainty are within a replay-derived bound. Do not invent that bound before replay measurements.
   - If the mapped coordinate is outside the active picture window, reject the candidate region; do not clamp or wrap at edges. Reject a region that crosses an unmodelled line boundary.
   - Per-source resampling is explicitly deferred. If nearest-integer selection cannot meet the measured seam/registration requirement, evaluate a separate resampling design with its own image-quality, latency and CPU measurements before changing this contract.

5. **Line/decode validity**
   - Direct-lock lines are preferred.
   - Holdover may remain eligible only for a bounded age and with a decaying score.
   - Reject stale, missing, ambiguous or generation-crossing rows.
   - A source with a high RSSI but invalid sync/registration is ineligible.

6. **Colour validity**
   - For colour output, require a valid burst/colour state and compatible PAL V-switch state.
   - If colour is not valid, the source may be eligible only for the explicit grayscale fallback; it must not be treated as a colour-valid candidate.
   - Do not mix chroma from one receiver with luma from another.

These gates must dominate the score. High detail, high RSSI or high signal level cannot make an unlocked or misregistered row eligible.

## 5. Low-cost local quality score

Compute line-level features once per completed line, then region-level features with a single pass over that source row. Avoid expensive per-pixel floating-point statistics for every candidate.

### Features

| Feature | Meaning | Suggested source |
|---|---|---|
| `Ssync` | Confidence in line timing and sync | Direct-lock flag, holdover age, per-line sync levels; decoder `sync_snr` as a slower prior with freshness |
| `Snoise` | Lower local luma noise is better | High-frequency luma residual / flat-area noise estimate; avoid mistaking edges for noise |
| `Schroma` | Colour/burst quality | `LineColour.on`, burst size, phase-error/stability, `calm`, PAL `v_switched` agreement |
| `Srail` | Output-rail occupancy (weak scene-dependent feature) | Fraction of RGBX pixels near black/white output rails; never treat this alone as ADC/RF clipping |
| `Sdetail` | Useful picture detail | Local luma edge energy after subtracting/penalising the noise estimate; cap the result |
| `Stability` | Persistence of a source's recent quality | Weak tie-breaker only; never a primary selector |

Do not use raw pixel variance as “detail”: random noise also raises variance. A simple high-pass residual and edge measure should be combined so that noisy snow does not beat a clean edge.

RSSI is not a quality score for decoded video. It can be a slow prior for diagnostics, but the selector should prefer the source with the better decoded sync, noise, colour and clipping characteristics.

### Candidate formula

Normalize each main feature to [0,1]. A first replay-tuning seed is:

```text
Q = 0.30*Ssync
  + 0.25*Snoise
  + 0.20*Schroma
  + 0.15*Srail
  + 0.10*Sdetail
```

Add temporal stability only as a small tie-breaker after the main score (for example, a maximum 0.05 score delta). The weights are starting values for replay experiments, not calibrated constants.

Definitions:
- `Ssync`: 1 for fresh direct lock; holdover decays with age; sync SNR can modulate it.
- `Snoise`: monotonic inverse of local noise, clamped to [0,1].
- `Schroma`: 0 when colour is invalid; otherwise combines burst size, phase-error stability and `calm`. PAL V-switch mismatch is a hard rejection, not a small penalty.
- `Srail`: a weak, scene-dependent output-rail occupancy feature. It may be used only as a low-weight heuristic after normalization; dark/bright legitimate scene content can naturally reach output rails. It is not an ADC/RF clipping detector and must not be a hard eligibility gate. Prefer a real front-end overload/sample-clipping indicator if one becomes available.
- `Sdetail`: clamped edge energy after a noise penalty.
- `Stability`: a weak preference for the incumbent when two candidates are otherwise nearly equal.

Use a wider analysis context than the output tile (for example, the tile plus 8 pixels on each side) so that noise/detail estimates do not jump at region boundaries. The selected output remains only the configured 2/4/8/16-pixel region. A per-line pass can accumulate luma, luma-square, gradient and clipped-pixel prefix sums; each region then needs only a few scalar lookups.

## 6. Hysteresis, dwell and fallback

### Source switching

Maintain per region:
- current source ID;
- current smoothed score;
- challenger source ID and consecutive-win count;
- last switch line/field;
- current eligibility and source generation.

Switch policy:
- If the incumbent becomes hard-ineligible, switch immediately to the best eligible source.
- Otherwise, switch only if the challenger beats the incumbent by a margin for 2–3 consecutive lines (initial tuning value).
- Smooth scores over a short 2–4-line window; do not wait for a whole frame.
- Reset hysteresis on source/decoder/input generation change, standard change, or loss of line registration.
- Do not crossfade or blend RGB values during a switch. Copy complete RGBX pixels from the new source.

This reduces flicker when scores vary slightly from line to line while still allowing rapid failover when the current source becomes invalid.

### No-valid-source fallback

1. If at least one colour-valid source is eligible, select only among colour-valid candidates for colour output.
2. If no source has valid colour but one or more sources have a valid sync/row, select the best line and copy its decoder-produced grayscale RGBX pixels.
3. If no source has a valid line, hold the last completed region for at most one field; after that, output neutral black/invalid and increment an invalid-region counter.
4. Never fill a colour-invalid region by borrowing chroma from a different receiver.

A fallback must not wait indefinitely for a missing receiver. Expire stale rows by source time and generation.

## 7. PAL/NTSC boundary correctness

### PAL

- PAL's burst V component alternates by line; the decoder detects and stores `v_switched`.
- The line drawer's PAL-D colour path uses that state and neighbouring-line colour information.
- A one-line mis-registration can pair opposite V-switch states and produce a hue error even when each source's individual picture looks correct.
- Require correct field/row association and compatible V-switch parity before switching colour regions.
- Test both possible initial field parities, one-line offsets and a source that loses/reacquires field lock.

### NTSC

- NTSC does not use PAL's alternating V switch, but the burst phase is tracked per line.
- The decoder rotates chroma by its local burst reference before converting to RGBX.
- A burst phase slip, weak burst or different residual phase/gain between decoders can still create a hue/saturation seam at a source boundary.
- Require stable colour-killer state and acceptable phase error; compare the actual decoded RGBX output against common colour bars.
- Do not compare independent decoders' raw phase values without accounting for their local references.

### What whole-pixel copying does and does not guarantee

It guarantees that each output pixel comes from one complete source pixel; it avoids component-level mixing. It does **not** equalize:
- source black/white levels or gamma;
- colour saturation and residual hue;
- per-source burst phase error;
- residual sub-pixel horizontal offset;
- filter/group-delay differences.

Do not add per-source colour correction or crossfade in the first selector version. First measure the seams. If later calibration is needed, make it an explicit per-source RGB transform with its own validation; do not hide it inside region scoring.

## 8. Bounded data flow and latency

1. Each decoder emits a completed-line callback after the final RGBX row is ready. In comb mode, metadata must travel with the delayed row (one NTSC line / two PAL lines).
2. The callback's pixel pointer is borrowed. Copy the row into a fixed-capacity per-source line slot before returning.
3. A fusion coordinator consumes rows in source-time order, not callback-arrival order, and uses FUS-002's bounded line registration.
4. Retain only the number of pending lines required for maximum measured skew, comb delay and a small safety margin.
5. Score regions and copy whole RGBX pixels into one output row/strip buffer. Do not keep full decoded frames for every receiver.
6. If a source is late, expire its row and use another eligible source. Never block a decoder thread waiting for another receiver.
7. Keep the existing FrameSink path untouched when fusion is disabled or only one source is active. The one-source output must remain byte-identical.

The selector is downstream of each decoder. It must not feed timing, sync or colour corrections back into any receiver's FrontEnd/Decoder.

## 9. Dependency review: FUS-001 and FUS-002

PR #24 and PR #25 were merged into `main` as the FUS-001/FUS-002 design contracts. The merge records the agreed semantics; it does not demonstrate runtime implementation, calibrated timestamps or successful replay. The following implementation/validation requirements remain:

1. **Line coordinate:** `LineInfo::ls` is the decoder's tracked line-grid origin, not necessarily the raw observed hsync edge. Name and document it as `line_origin_sample`; distinguish direct hsync detection from holdover.
2. **Comb metadata:** capture per-line lock/holdover and `LineColour` metadata at the original line event and carry it through `LineSeparator::Place` with the delayed RGBX row.
3. **Timestamp convention:** `blk_end` is exclusive while `t_end` is described as the time of the last sample. PR #25 now uses the corrected candidate `t_line = t_end - ((blk_end - 1) - line_origin_sample) / fs`, rather than the old off-by-one form. The indexing correction is in the PR branch; verify the sample-time convention and PLL line-origin interpretation with deterministic replay before treating it as calibrated.
4. **Input discontinuity:** `Radio::handle_watch()` detects bank generation/sequence gaps and sets `DemodBlock::gap`; `decode_loop()` currently applies that flag to `FrameGate`, not directly to the decoder. Decoder `stream_epoch` increments on acquisition/re-phase/standard/comb changes, but is not guaranteed to increment immediately at the first post-gap line. Add a separate input-stream generation/discontinuity token.
5. **Decoder recreation:** `Radio::new_front_end()` constructs a new `FrontEnd`; decoder-local `stream_epoch` and a new `field_sequence` can restart. Include a decoder-instance/session generation in addition to physical `source_id`.
6. **Horizontal transform:** if source pixel periods differ, the transform needs the ratio term:
   `x_ref = x_i * (tau_px_i / tau_px_ref) + (t0_i - t0_ref) / tau_px_ref`.
   The offset-only form assumes equal pixel periods.
7. **Field association:** use field-boundary/row-zero transitions, parity and timestamp cadence. Do not compare receiver-local `field_sequence` numbers for equality.
8. **Time domains:** preserve source-line time separately from callback arrival/draw-completion time; carry timestamp uncertainty and validity.

For the selector, the completed-line context should therefore include `source_id`, `decoder_generation`, `input_generation`, decoder-local `stream_epoch`, `field_sequence`, `field_parity`, `picture_row`, `line_origin_sample/time`, timestamp uncertainty, direct-lock/holdover flags, and colour metadata (`on`, `phase`, `size`, `calm`, `v_switched`, plus burst error if exposed).

## 10. Replay validation plan

Use synthetic IQ from `kp_gen`, replay with `kp_replay`, and the simulated receiver path where a live radio/queue lifecycle is needed.

| Test | Setup | Pass condition |
|---|---|---|
| Single source | Fusion disabled; fixed NTSC and PAL fixtures | RGBX output byte-identical to the existing decoder baseline. |
| Clean two-source | Same pattern, known integer/fractional horizontal offset, different noise levels | Correct registration; selector chooses the cleaner source without visible seam or frame delay. |
| Region-size sweep | Repeat at 2/4/8/16 px | Record CPU, latency, region switches and visible boundary artefacts; choose based on measured trade-off. |
| PAL V-switch | Offset one source by one line / opposite initial field parity | No colour-region switch while V-switch/row parity is inconsistent; recover after alignment. |
| NTSC burst phase | Inject phase error, drift and burst dropouts independently | Reject unstable colour source; no hue flicker at boundaries. |
| Colour-invalid source | One source has valid sync but colour killer off | Use it only as grayscale fallback when no colour-valid source exists; never splice chroma. |
| Noise vs detail | Add noise to one source while keeping the other sharper | Noise does not win by increasing raw variance/edge energy. |
| Clipping | Clip highlights or sync/blanking levels on one source | Clipped region receives lower score or becomes ineligible. |
| RSSI trap | High-RSSI source with poor decoded sync/picture; lower-RSSI clean source | Clean decoded source wins; RSSI is not the selector. |
| Hysteresis | Alternate scores around the switch threshold | No per-line source flicker; hard loss still fails over immediately. |
| Stale/gap | Drop banks, restart a stream, recreate FrontEnd | No old row pairs with a new generation; queue remains bounded. |
| No valid source | All lines invalid or stale | Bounded one-field hold, then neutral invalid output; no indefinite stale picture. |
| PAL/NTSC mismatch | Different standards on two sources | No fusion until both agree on the standard. |

The current `kp_replay` tool is diagnostic rather than a pass/fail harness; the test runner should parse expected lock, colour and frame results and return nonzero on failure. Do not treat a successful process exit alone as a selector pass.

For fractional horizontal registration, the first selector version uses nearest-integer source coordinates only. The signed fractional residual and its uncertainty remain explicit eligibility inputs; replay determines the acceptable bound. No interpolation/resampling is performed in this version. Out-of-range coordinates invalidate the candidate rather than being clamped. This keeps the output as untouched complete RGBX source pixels and avoids silently adding an unmeasured resampling kernel/latency.

## 11. Source references

**Current decoder/pixel pipeline**
- [Frame and RGBX pixel contract](../../../native/dsp/video.h)
- [RGBX byte layout and YUV-to-RGB conversion](../../../native/dsp/pixels.h)
- [Per-line RGB / colour drawing](../../../native/dsp/line_draw.cpp)
- [Burst lock and LineColour metadata](../../../native/dsp/burst_lock.h)
- [Burst phase and PAL V-switch detection](../../../native/dsp/burst_lock.cpp)
- [PAL/NTSC subcarrier and BT.601 picture window](../../../native/dsp/video_std.h)
- [Decoder line tracking, comb and row finalisation](../../../native/dsp/video.cpp)
- [Comb row delay and metadata storage](../../../native/dsp/line_separator.h)
- [Comb row output](../../../native/dsp/line_separator.cpp)
- [GLES RGBX upload](../../../native/render/video_renderer.cpp)

**Radio timing / replay**
- [Radio bank gap detection and decode loop](../../../native/radio/radio.cpp)
- [Radio receiver ownership](../../../native/radio/radio.h)
- [Decode block timestamp metadata](../../../native/radio/decode_queue.h)
- [Synthetic IQ generator](../../../native/tools/kp_gen.cpp)
- [IQ replay tool](../../../native/tools/kp_replay.cpp)
- [Native decoder tests](../../../native/tests/decoder_tests.cpp)

**Dependency proposals under review**
- [FUS-001 proposal, PR #24](https://github.com/Piroman1200/Analog-SDR-FPV/pull/24)
- [FUS-002 proposal, PR #25](https://github.com/Piroman1200/Analog-SDR-FPV/pull/25)

## 12. Handoff and limits

- **Branch:** `reviewer/fus-003`
- **Deliverable:** `agents/chatgpt-reviewer/results/001-pixel-region-fusion-selector.md`
- Design only. No application source or tests changed.
- No numerical weights, hysteresis thresholds, registration tolerance or region size are claimed as calibrated.
- PR #24/#25 are merged design contracts; their live implementation and deterministic replay/hardware validation remain outstanding.
- No replay build or physical multi-receiver test was run.

## REVIEW CORRECTIONS — FUS-002 TIMESTAMP STATUS (2026-12-10)

PR #25's current head now includes the exclusive-end indexing correction to the candidate line-time equation. This fixes the `blk_end` exclusive-index arithmetic in the design note; it does not by itself prove that the line-origin coordinate is a measured hsync event or validate the timestamp against replayed recordings. Keep FUS-003 gated on the remaining FUS-001 line metadata/generation contract and replay validation of FUS-002.

Source audit confirmed the actual RGBX store path processes four pixels per vector (`native/dsp/line_draw.cpp`) and writes byte order R,G,B,0xff (`native/dsp/pixels.h`). PAL's `v_switched` is derived in `BurstLock::line()` and consumed by both the line drawer and comb separator. PAL does not use the NTSC noisy-burst mean mode; when PAL sync is too noisy, the burst path is cut rather than averaging across lines.

No application code or tests changed; this remains a design-only review correction.