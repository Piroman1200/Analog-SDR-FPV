# Review: completed decoded-line sink (PR #49)

- TASK ID: CLAUDE-REVIEW-FUS-005 (ad-hoc, advisory; not a required sign-off)
- STATUS: COMPLETE (post-merge review)
- Reviewed: `main` @ `002467a` — `native/dsp/{video.cpp,video.h,line_time.h,line_separator.*,line_draw.*,fold.cpp}`, `native/tests/{line_sink,line_time}_tests.cpp`

## FINDINGS
Contract is careful and well tested. No correctness blocker found; the main risks are integration gaps toward FUS-006 and sentinel conventions.

1. **MEDIUM — missing fields the downstream needs (FACT).** `CompletedLine` has `holdover` but no holdover age / time since last direct hsync lock, and no PAL V-switch *compatibility*. `fusion_quality.h` requires both (`holdover_age_seconds`, `pal_v_switch_compatible`). Either add them here (decoder knows when lock was lost) or specify the adapter that derives them.
2. **MEDIUM — `0.0` as "unknown time" sentinel, inconsistently applied.** `tracked_line_origin_time` treats `blk_t == 0.0` as unknown, and `row_completion_time` requires `blk_t > 0.0`, but negative times pass the former. A commit message says "reject nonpositive source timestamps"; the code rejects only exactly 0. Meanwhile FUS-006 tests use `0.0` and negative times as valid. Recommend explicit validity flags end-to-end and no magic value (or reject `<= 0` consistently and document it).
3. **LOW — dropped rows are silent.** In comb mode `sep.draw()` returns false across epoch/generation/field-sequence boundaries and after `set_line_sink_identity()` (`sep.forget()`), so 1–2 rows per boundary never reach the sink. Correct behaviour, but downstream alignment must treat missing `picture_row`s as normal; worth one sentence in `video.h` and a test asserting the gap size.
4. **LOW — identity change does not bump `stream_epoch`.** It relies on generation fields in `Place` comparisons instead. Works today because every comparison includes generations; a future comparison that checks only `epoch` would regress. Consider bumping `stream_epoch` too (defence in depth).
5. **LOW — precision edge.** `tracked_line_origin_time_from_grid`: for tiny `fractional_part`, `1.0 - fractional_part` can round to 1.0 and the line is rejected (nullopt) rather than rounded. Negligible rate; note only.
6. **OK (FACT).** Notch and comb paths are mutually exclusive, so each row is emitted once. Group-delay correction is constant and correct for the fixed 23-tap filters (channel filter is never bypassed when constructed; `_chan` pointer is set at construction). 2^52 sample guard ≈ 7 years at 20 MS/s — fine. Sink work skipped when no sink is set; legacy `LineTimes` unchanged. `fold.cpp` non-finite guards are a sensible fast-math hardening.

## IMPLEMENTATION
Review only; no code changes.

## TESTS
- `cmake -DFPVDROID_RADIO=OFF -DCMAKE_CXX_FLAGS=-fsanitize=address,undefined`, `ctest -E hdzero`: radio, scan, fusion, fusion_quality, decoder (128 s), line_sink, line_time PASS (remaining tests not awaited due to time limit).
- One `-Warray-bounds` memmove warning from libstdc++ in the build (GCC 13); not traced to a file.
- NOT tested: Android build, two-thread demod/decode mode, real captures.

## CONCERNS
Findings 1–2 high confidence (direct code reading). No timing measurements performed.

## HANDOFF
1. Add holdover age (and PAL compatibility source) to `CompletedLine` or define the adapter — prerequisite for FUS-006 integration.
2. Unify time-validity convention across `line_time.h`, `video.cpp` and `fusion_quality`.
3. Document and test row gaps at epoch/generation boundaries.
4. Bump `stream_epoch` on identity change.
5. Trace the `-Warray-bounds` warning.
