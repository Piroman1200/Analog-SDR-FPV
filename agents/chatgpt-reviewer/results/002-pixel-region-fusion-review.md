# REV-002 — Review pixel-region fusion architecture

**STATUS:** COMPLETE  
**REVIEWED:** PR #12, `docs/pixel-region-fusion.md`  
**PR head:** `3b21340a6c01d7ad01a8f522d0ca368adc81d0a3`  
**Base inspected:** `main` at `c2c5d0d060855c08531a22630836767050178534`  
**Scope:** Read-only architecture review against the existing native decoder, radio and renderer.

## FINDINGS

### F-01 — BLOCKER: Current application has no independent multi-dongle receive/decode paths

`native/radio/radio.h` describes and owns one `wsdr::Receiver`, one `FrontEnd`, one decode queue/thread and one frame gate. `Radio::new_front_end()` creates a single `FrontEnd`; `handle_watch()` unpacks path A, optionally obtains path B, combines the two IQ paths in `combine_antennas()`, then sends the combined stream through that one front end.

The existing diversity modes are two-antenna IQ combine/best-path selection inside one RTL8812BU receiver, not two independent dongles with separate decoders. PR #12's stated input—decoded video from independent RTL8812BU receivers—therefore requires a separate acquisition/USB ownership and scheduling design before this fusion stage can receive two sources. The document should explicitly mark that prerequisite and avoid implying that the current app already provides these streams.

**Recommendation:** Add a prerequisite stage for multi-dongle acquisition, independent per-device timestamps and independent decoder instances; define how USB bandwidth, device loss, tuning and scheduling are handled. Do not implement fusion until two decoded streams can be supplied reproducibly.

### F-02 — BLOCKER: Existing public decoder callback cannot deliver 4-pixel regions with the proposed latency

`native/dsp/video.h` exposes `FrameSink(const Frame&)`. A `Frame` contains a pointer to a full RGBX picture plus changed row range `[y0,y1)`; with `PictureOpts::strips`, output is in strips of `kStripRows = 32` field lines, not horizontal pixel regions. The callback does not expose a decoded-line or pixel-region event.

Internally, `Decoder::render_line()` draws a complete row. `LineDrawer::draw()` and `LineSeparator::draw()` operate on whole rows; the comb separator intentionally holds a line until its neighbouring line(s) arrive (one line NTSC, two PAL). The current renderer's `upload()` accepts changed row ranges, not horizontal spans.

Consequently, a post-decoder implementation using the current `FrameSink` would have to wait for a strip/frame or repeatedly copy/patch a shared picture buffer. Neither meets the document's stated region-as-soon-as-available contract. A genuinely streaming implementation needs a new internal line/region handoff, likely adjacent to line drawing, and an explicit buffer ownership/lifetime contract.

**Recommendation:** Make interface feasibility a hard Stage A gate. Specify whether fusion is inserted inside `Decoder`, between a new line sink and frame assembly, or elsewhere. Include worst-case waiting caused by quality context and PAL/NTSC comb dependencies in the latency budget.

### F-03 — HIGH: The decoder does not expose the per-line metadata needed for cross-source registration

The public `Frame` has only aggregate `LineTimes{t_first,t_last}`; it does not carry per-line timestamps, source identity, line number, field parity, active-video start, per-line horizontal phase or alignment uncertainty. `DecoderStats` exposes current grid/field diagnostics, but not a stable per-line metadata stream.

Internally the decoder has line/field state (`line_start`, `line_idx`, `cur_field`, `field_line0`) and `LineInfo`, but these are not part of the public output contract. Two independent decoders' local line counters are not inherently in the same epoch or phase. A cross-channel association algorithm needs explicit rules for startup, missing fields, standard changes, dropped blocks, stream restarts and field parity—not just a residual horizontal offset.

**Recommendation:** Define a timestamped per-line descriptor from each decoder, including source/stream epoch, detected standard, field parity, line identity or estimated field-relative position, active-video sample origin, pixel sampling step, lock/confidence and uncertainty. Define how corresponding lines are associated and when uncertainty makes a source ineligible. Do not assume counters from separate decoders are directly comparable.

### F-04 — HIGH: Chroma and pixel-format limitations are understated

The current public decoder output is already RGBX (4 bytes per pixel), not component-separated YUV. `LineDrawer` maintains PAL-D previous-line U/V state; `LineSeparator` has PAL-specific V-switch handling and a two-line comb lag. The decoder's RGB output therefore contains colour-decoder decisions and temporal dependencies that cannot be undone by a downstream selector.

Selecting complete RGB pixels from one source per region is a sensible conservative first experiment, but switching boundaries can still expose differences in each decoder's colour phase, hue, gain, black level and PAL line history. The document's claim that complete-pixel copying addresses chroma compatibility is not sufficient by itself: it avoids averaging incompatible chroma, but does not guarantee a visually seamless boundary.

**Recommendation:** Add boundary tests using colour bars, saturated transitions, PAL V-switch patterns and mismatched decoder colour phase/levels. Initially consider luma-only selection or per-source colour normalization as separate experiments, but do not prescribe either before replay measurements. State that RGB region switching can create seams even when each selected pixel is internally valid.

### F-05 — MEDIUM: The flywheel stage should reuse and expose existing per-decoder tracking, not assume a missing subsystem

`native/dsp/video.cpp` already contains a per-`Decoder` horizontal line grid/PLL that freewheels and re-phases, plus `FieldRhythm` for vertical field timing. `VertSync` measures vertical sync and feeds the field rhythm. Each `FrontEnd` owns its decoder, so separate front ends would already have independent tracking state.

The design's Stage B describes implementing or exposing independent horizontal and vertical flywheel synchronisers. That is directionally correct for separate streams, but the repository already implements both forms of timing recovery inside each decoder. The missing work is primarily multi-instance integration, observability and export of timing/lock metadata, not necessarily a new flywheel algorithm.

**Recommendation:** Reword Stage B as verify-and-expose existing per-FrontEnd horizontal/vertical tracking; only propose algorithm changes if replay tests demonstrate a concrete deficiency. Test that decoder instances remain isolated.

### F-06 — MEDIUM: Latency model needs to account for existing decoder buffering and line-level processing

The design correctly rejects full-frame buffering, but the current path has several existing delays: decoder filters run ahead of sync tracking; the comb path retains neighbouring whole lines; optional strip output emits 32 field lines at a time; the screen/render path may upload and present only at display cadence. `LineTimes` describes when source samples were taken, but not fusion decision completion or display presentation.

**Recommendation:** Separate (1) source capture time, (2) decoder line availability, (3) fusion decision time, (4) frame/strip callback time and (5) display presentation time. Report added fusion latency separately from the decoder's existing delay. Measure median and tail latency under both comb and notch paths, PAL and NTSC, and strips on/off.

## VERIFIED FACTS

- `native/dsp/video.h`: public output is RGBX `Frame`; callbacks contain changed row ranges; strips are 32 field lines; `LineTimes` is aggregate first/last sample time.
- `native/dsp/video.cpp`: each `Decoder` owns horizontal line tracking, `FieldRhythm`, vertical sync, line drawing and frame assembly.
- `native/dsp/line_draw.h`: line drawing produces an RGB row; PAL-D colour state includes previous-line U/V.
- `native/dsp/line_separator.h`: comb processing retains lines and has PAL/NTSC-dependent lag.
- `native/render/video_renderer.h`: renderer uploads changed row ranges, not horizontal regions.
- `native/radio/radio.h` and `radio.cpp`: current `Radio` owns one receiver/front end; its two-path diversity is IQ-domain antenna combining before decoding.
- No application code was changed. No build, test suite, or hardware test was run; this was a source/documentation review.

## IMPLEMENTATION

None. Read-only review of PR #12 against the base source tree.

## TESTS

- Inspected PR #12 diff and exact head SHA.
- Inspected `video.h/.cpp`, `line_draw.h`, `line_separator.h`, `field_rhythm.h`, `vert_sync.h`, `video_renderer.h`, `radio.h/.cpp` and JNI integration.
- No executable tests run.

## CONCERNS

The high-level selection concept is plausible, and the document is appropriately cautious about 4 pixels being an experimental starting point. However, the current architecture is single-dongle/two-antenna and whole-line/frame/strip oriented. PR #12 should remain a design proposal until multi-dongle input, timestamped line metadata and a low-latency line/region handoff are designed and validated.

## HANDOFF

**STATUS: COMPLETE** — review findings are actionable. Recommend keeping PR #12 draft and revising the architecture around F-01 through F-04 before implementation.
