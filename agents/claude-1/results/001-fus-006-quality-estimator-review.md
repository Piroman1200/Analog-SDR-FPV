# Review: FUS-006 decoded-video quality estimator (PR #67)

- TASK ID: CLAUDE-REVIEW-FUS-006 (ad-hoc review requested by user; advisory, not a sign-off)
- STATUS: COMPLETE
- Reviewed: `main` @ `ce61ea1` — `native/dsp/fusion_quality.{h,cpp}`, `native/tests/fusion_quality_tests.cpp`, `native/CMakeLists.txt`

## FINDINGS
Gating and API contract are sound. The scoring heuristic is weaker than the tests imply; acceptable as a scaffold, not yet suitable to drive raw per-region selection.

1. **HIGH — per-region decisions are noisy at the default width (FACT, measured).** Same content, two Gaussian noise levels, 500 synthetic 720-px rows; % of regions where the cleaner copy scores higher:

   | region_pixels | σ4 vs σ8 | σ8 vs σ16 | σ8 vs σ32 |
   |---|---|---|---|
   | 4 (default) | 72% | 68% | 81% |
   | 8 | 82% | 77% | 91% |
   | 16 | 91% | 86% | 97% |

   A selector on raw scores will produce a speckled patchwork. Before selector integration: vertical smoothing of scores across registered rows (per region column EMA), switching hysteresis, and consider default width 8–16.
2. **HIGH — blind to noise on fine texture (FACT, measured).** Mean score on a 2-px-period pattern: 0.650 at σ=0…16, 0.652 at σ=32. The curvature proxy cannot separate detail from snow, and `detail_score` rewards both. Foliage/grass is common in FPV. INFERENCE: a relative estimate (|A−B| residual, or each candidate against previous fused output) is more robust than per-source absolute heuristics.
3. **MEDIUM — tests overstate coverage.** `(i*37+11)%2` is plain even/odd alternation, not random snow; `noise_never_improves_score` also uses deterministic ±16. Neither exercises finding 2. Missing the property fusion needs: same content + more noise ⇒ lower score per region. Add a seeded-RNG paired test with a minimum win-rate threshold.
4. **MEDIUM — compressed dynamic range / weight interplay.** Locked `sync_score` contributes a constant 0.40, so clean vs σ=64 spans only ~0.85→0.64, while holdover at age 0 drops to ~0.67 — a fresh-holdover clean line ties a σ≈32 locked line. Weights should be set from replay.
5. **MEDIUM — zero tolerance on future timestamps.** `source_line_time_seconds > now_seconds` rejects lines even 1 ns ahead. With extrapolated per-receiver line times, jitter will cause spurious ineligibility. Allow ≤ ~1 line period.
6. **MEDIUM — no producer for `holdover_age_seconds` / `pal_v_switch_compatible`.** `CompletedLine` (PR #49) carries neither; an adapter that defaults them makes holdover always "fresh" and PAL always compatible. Needs an explicit adapter + test before integration.
7. **LOW.** `mean_gradient` divides by region width while `gradient_count` includes halo pixels; luma recomputed 3–4× per pixel (precompute one luma row on the Android hot path); `holdover && sync_locked` silently accepted; "preflight" comment in the pair function doesn't match behaviour (double `eligible_metadata` evaluation, harmless). Untested: `pixels.size()<3`, `region_pixels > width`, NaN/negative `now_seconds`/`holdover_age_seconds`, aliased `output_a`/`output_b`.
8. **OK.** RGBX reads via `uint8_t*` are aliasing-safe; finite checks are fast-math-safe; pair correspondence intentionally ignores local counters (matches DISPATCH step 3); PAL grayscale fallback correct; RSSI excluded.

## IMPLEMENTATION
Review only; no code changes.

## TESTS
- `g++ -std=c++20 -O2 -Wall -Wextra -fsanitize=address,undefined` of `fusion_quality.cpp` + its tests: PASS, no warnings, no sanitizer findings.
- `ctest` (FPVDROID_RADIO=OFF, ASan+UBSan): `fusion_quality` PASS.
- Two throwaway probe programs (not committed) with synthetic luma + Gaussian noise; results above.
- NOT tested: real decoded video, replay captures, Android/ARM, performance. Gaussian noise ≠ FM-demod noise (impulsive, line-correlated); confirm finding 2 on replay.

## CONCERNS
Findings 1–2 are high confidence on synthetic data, medium for real video. Finding 6 is high confidence from reading the PR #49 struct.

## HANDOFF
1. Add a seeded paired noise test with a win-rate threshold (would currently fail at width 4 for small noise gaps).
2. Add temporal smoothing + hysteresis in the selector, not in the estimator.
3. Define who computes `holdover_age_seconds` and `pal_v_switch_compatible` from `CompletedLine`, with tests.
4. Add a small future-time tolerance.
5. Tune weights/region width from replay once captures exist.
