#include "fusion_quality.h"
#include "fusion.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <vector>

using kp::fusion::LineQualityMetadata;
using kp::fusion::QualityOptions;
using kp::fusion::RegionQuality;
using kp::fusion::score_line_regions;

namespace {
bool check(bool ok, const char *message) {
  if (!ok) std::cerr << "FAIL: " << message << '\n';
  return ok;
}
uint32_t rgb(uint8_t y) { return static_cast<uint32_t>(0xff000000u | (uint32_t(y) << 16) | (uint32_t(y) << 8) | y); }
LineQualityMetadata valid_meta() {
  LineQualityMetadata m;
  m.samples_valid = true; m.identity_valid = true; m.registration_valid = true;
  m.sync_locked = true; m.colour_valid = true; m.source_line_time_valid = true;
  m.source_line_time_seconds = 0.0; m.field_parity = 0; m.picture_row = 42;
  return m;
}

bool clean_edge_beats_snow() {
  constexpr std::size_t width = 64;
  std::array<uint32_t, width> clean{}, snow{};
  for (std::size_t i = 0; i < width; ++i) {
    clean[i] = rgb(i < width / 2 ? 40 : 210);
    snow[i] = rgb(((i * 37 + 11) % 2) ? 220 : 30);
  }
  std::array<RegionQuality, 4> qc{}, qn{};
  const auto meta = valid_meta();
  if (!check(score_line_regions(clean, meta, {16, true}, qc), "clean edge rejected")) return false;
  if (!check(score_line_regions(snow, meta, {16, true}, qn), "snow row rejected")) return false;
  float clean_mean = 0, snow_mean = 0;
  for (std::size_t i = 0; i < qc.size(); ++i) {
    clean_mean += qc[i].score;
    snow_mean += qn[i].score;
  }
  return check(clean_mean > snow_mean, "random snow scored above a clean edge") &&
         check(qc[0].eligible && qn[0].eligible, "valid lines marked ineligible");
}

bool noise_never_improves_score() {
  constexpr std::size_t width = 32;
  std::array<uint32_t, width> flat{}, noisy{};
  flat.fill(rgb(128));
  for (std::size_t i = 0; i < width; ++i) noisy[i] = rgb(static_cast<uint8_t>(i % 2 ? 144 : 112));
  std::array<RegionQuality, 2> a{}, b{};
  const auto meta = valid_meta();
  if (!check(score_line_regions(flat, meta, {16, true}, a), "flat row rejected")) return false;
  if (!check(score_line_regions(noisy, meta, {16, true}, b), "noisy row rejected")) return false;
  return check(a[0].score >= b[0].score && a[1].score >= b[1].score,
               "increasing random luma noise improved score");
}

bool hard_gates() {
  std::array<uint32_t, 16> pixels{};
  pixels.fill(rgb(100));
  std::array<RegionQuality, 4> scores{};
  auto meta = valid_meta();
  for (int gate = 0; gate < 5; ++gate) {
    meta = valid_meta();
    if (gate == 0) meta.samples_valid = false;
    if (gate == 1) meta.identity_valid = false;
    if (gate == 2) meta.registration_valid = false;
    if (gate == 3) { meta.sync_locked = false; meta.holdover = false; }
    if (gate == 4) meta.colour_valid = false;
    if (!check(score_line_regions(pixels, meta, {4, true}, scores), "hard-gate row rejected as malformed")) return false;
    for (const auto &s : scores)
      if (!check(!s.eligible && s.score == 0.0f, "invalid line passed a hard eligibility gate")) return false;
  }
  meta = valid_meta(); meta.pal = true; meta.pal_v_switch_compatible = false;
  if (!check(score_line_regions(pixels, meta, {4, true}, scores), "PAL mismatch row rejected as malformed")) return false;
  for (const auto &s : scores) if (!check(!s.eligible, "PAL V-switch mismatch was not rejected")) return false;

  meta = valid_meta(); meta.sync_locked = false; meta.holdover = true;
  if (!check(score_line_regions(pixels, meta, {4, true}, scores), "holdover row rejected")) return false;
  for (const auto &s : scores) if (!check(s.eligible && s.score < 1.0f, "holdover was not bounded below direct lock")) return false;
  return true;
}

bool freshness_and_holdover_age_gates() {
  std::array<uint32_t, 16> pixels{};
  pixels.fill(rgb(120));
  std::array<RegionQuality, 4> scores{};
  QualityOptions options{};
  auto meta = valid_meta();

  meta.source_line_time_seconds = -0.051;
  if (!check(score_line_regions(pixels, meta, options, scores), "stale row malformed")) return false;
  for (const auto &s : scores) if (!check(!s.eligible, "stale source line remained eligible")) return false;

  meta = valid_meta(); meta.source_line_time_seconds = 0.001;
  if (!check(score_line_regions(pixels, meta, options, scores), "future row malformed")) return false;
  for (const auto &s : scores) if (!check(!s.eligible, "future source timestamp remained eligible")) return false;

  meta = valid_meta(); meta.sync_locked = false; meta.holdover = true;
  meta.holdover_age_seconds = 0.051;
  if (!check(score_line_regions(pixels, meta, options, scores), "expired holdover malformed")) return false;
  for (const auto &s : scores) if (!check(!s.eligible, "expired holdover remained eligible")) return false;

  meta = valid_meta(); meta.source_line_time_seconds = std::numeric_limits<double>::quiet_NaN();
  if (!check(score_line_regions(pixels, meta, options, scores), "NaN timestamp malformed")) return false;
  for (const auto &s : scores) if (!check(!s.eligible, "NaN timestamp remained eligible")) return false;
  return true;
}


bool future_timestamp_tolerance_and_contradictory_lock() {
  std::array<uint32_t, 16> pixels{};
  pixels.fill(rgb(120));
  std::array<RegionQuality, 4> scores{};
  QualityOptions options{};
  auto meta = valid_meta();

  meta.source_line_time_seconds = options.now_seconds + 0.00005;
  if (!check(score_line_regions(pixels, meta, options, scores),
             "timestamp within future-skew tolerance was malformed")) return false;
  for (const auto &s : scores)
    if (!check(s.eligible, "timestamp within future-skew tolerance was rejected")) return false;

  meta.source_line_time_seconds = options.now_seconds + options.max_future_skew_seconds + 0.000001;
  if (!check(score_line_regions(pixels, meta, options, scores),
             "timestamp beyond future-skew tolerance was malformed")) return false;
  for (const auto &s : scores)
    if (!check(!s.eligible, "timestamp beyond future-skew tolerance remained eligible")) return false;

  meta = valid_meta();
  meta.holdover = true;
  if (!check(score_line_regions(pixels, meta, options, scores),
             "contradictory sync metadata was malformed")) return false;
  for (const auto &s : scores)
    if (!check(!s.eligible, "contradictory sync/holdover metadata remained eligible")) return false;

  options.max_future_skew_seconds = -0.001;
  scores.fill({0.25f, true});
  if (!check(!score_line_regions(pixels, valid_meta(), options, scores),
             "negative future-skew tolerance was accepted")) return false;
  for (const auto &s : scores)
    if (!check(s.eligible && s.score == 0.25f,
               "invalid future-skew option modified output")) return false;
  return true;
}

bool paired_row_correspondence_gates() {
  std::array<uint32_t, 16> a{}, b{};
  a.fill(rgb(100)); b.fill(rgb(110));
  std::array<RegionQuality, 4> qa{}, qb{};
  QualityOptions options{};
  auto ma = valid_meta(), mb = valid_meta();
  if (!check(score_line_pair_regions(a, ma, b, mb, options, qa, qb), "valid pair malformed") ||
      !check(qa[0].eligible && qb[0].eligible, "valid corresponding pair rejected")) return false;

  mb.pal = true;
  if (!check(score_line_pair_regions(a, ma, b, mb, options, qa, qb), "standard mismatch malformed")) return false;
  if (!check(!qa[0].eligible && !qb[0].eligible, "PAL/NTSC mismatch passed pair gate")) return false;

  mb = valid_meta(); mb.field_parity = 1;
  score_line_pair_regions(a, ma, b, mb, options, qa, qb);
  if (!check(!qa[0].eligible && !qb[0].eligible, "field parity mismatch passed pair gate")) return false;

  mb = valid_meta(); mb.picture_row++;
  score_line_pair_regions(a, ma, b, mb, options, qa, qb);
  if (!check(!qa[0].eligible && !qb[0].eligible, "picture row mismatch passed pair gate")) return false;

  ma = valid_meta(); ma.pal = true; ma.pal_v_switched = false;
  mb = valid_meta(); mb.pal = true; mb.pal_v_switched = true;
  score_line_pair_regions(a, ma, b, mb, options, qa, qb);
  if (!check(!qa[0].eligible && !qb[0].eligible, "PAL V-switch mismatch passed pair gate")) return false;

  // PAL V-switch mismatch blocks colour selection, but not the decoder's grayscale fallback.
  ma = valid_meta(); mb = valid_meta();
  ma.pal = true; mb.pal = true;
  ma.colour_valid = false; mb.colour_valid = false;
  ma.pal_v_switch_compatible = false; mb.pal_v_switch_compatible = false;
  ma.pal_v_switched = false; mb.pal_v_switched = true;
  options.require_colour = false;
  if (!check(score_line_pair_regions(a, ma, b, mb, options, qa, qb), "PAL grayscale pair malformed") ||
      !check(qa[0].eligible && qb[0].eligible, "PAL V-switch mismatch blocked grayscale fallback")) return false;
  options.require_colour = true;

  ma = valid_meta(); mb = valid_meta(); mb.source_line_time_seconds = -0.1;
  score_line_pair_regions(a, ma, b, mb, options, qa, qb);
  if (!check(qa[0].eligible && !qb[0].eligible, "stale candidate did not gate independently")) return false;

  ma = valid_meta(); mb = valid_meta(); mb.sync_locked = false; mb.holdover = true;
  mb.holdover_age_seconds = 0.025;
  score_line_pair_regions(a, ma, b, mb, options, qa, qb);
  if (!check(qa[0].score > qb[0].score, "direct sync was not preferred over holdover")) return false;

  std::array<RegionQuality, 5> overlapping{};
  overlapping.fill({0.25f, true});
  const auto before = overlapping;
  if (!check(!score_line_pair_regions(a, ma, b, mb, options,
                                      std::span<RegionQuality>(overlapping.data(), 4),
                                      std::span<RegionQuality>(overlapping.data() + 1, 4)),
             "overlapping paired output spans were accepted")) return false;
  for (std::size_t i = 0; i < overlapping.size(); ++i)
    if (!check(overlapping[i].score == before[i].score &&
               overlapping[i].eligible == before[i].eligible,
               "overlapping paired outputs modified result memory")) return false;
  return true;
}

bool extremes_and_determinism() {
  std::array<uint32_t, 19> black{}, white{}, textured{};
  black.fill(rgb(0)); white.fill(rgb(255));
  for (std::size_t i = 0; i < textured.size(); ++i)
    textured[i] = rgb(static_cast<uint8_t>((i * 47 + 13) & 255));
  QualityOptions options{};
  std::array<RegionQuality, 5> q_black{}, q_white{}, q_first{}, q_again{};
  if (!check(score_line_regions(black, valid_meta(), options, q_black), "black row rejected") ||
      !check(score_line_regions(white, valid_meta(), options, q_white), "white row rejected") ||
      !check(score_line_regions(textured, valid_meta(), options, q_first), "textured row rejected") ||
      !check(score_line_regions(textured, valid_meta(), options, q_again), "repeat textured row rejected"))
    return false;
  for (std::size_t i = 0; i < q_black.size(); ++i) {
    if (!check(q_black[i].eligible && q_white[i].eligible && q_first[i].eligible,
               "extreme or textured row marked ineligible") ||
        !check(q_black[i].score >= 0.0f && q_black[i].score <= 1.0f &&
               q_white[i].score >= 0.0f && q_white[i].score <= 1.0f &&
               q_first[i].score >= 0.0f && q_first[i].score <= 1.0f,
               "extreme or textured score outside [0,1]") ||
        !check(q_first[i].score == q_again[i].score, "quality scoring is not deterministic"))
      return false;
  }
  std::array<RegionQuality, 4> too_short{};
  too_short.fill({0.75f, true});
  if (!check(!score_line_pair_regions(black, valid_meta(), white, valid_meta(), options,
                                      too_short, too_short),
             "wrong paired output sizes accepted")) return false;
  for (const auto &q : too_short)
    if (!check(q.score == 0.75f && q.eligible, "malformed paired input modified output")) return false;
  return true;
}

bool bounds_and_partial_region() {
  std::array<uint32_t, 19> pixels{};
  pixels.fill(rgb(90));
  for (int region : {2, 4, 8, 16}) {
    const std::size_t count = (pixels.size() + static_cast<std::size_t>(region) - 1) /
                              static_cast<std::size_t>(region);
    std::vector<RegionQuality> out(count);
    if (!check(score_line_regions(pixels, valid_meta(), {region, true}, out), "supported region width failed")) return false;
    for (const auto &s : out)
      if (!check(s.eligible && s.score >= 0.0f && s.score <= 1.0f, "score outside normalized bounds")) return false;
  }
  std::array<RegionQuality, 4> untouched;
  untouched.fill({0.25f, true});
  if (!check(!score_line_regions(pixels, valid_meta(), {0, true}, untouched), "zero region width accepted")) return false;
  if (!check(!score_line_regions(pixels, valid_meta(), {3, true}, untouched), "unsupported region width accepted")) return false;
  for (const auto &s : untouched) if (!check(s.score == 0.25f && s.eligible, "malformed input modified output")) return false;
  return true;
}
bool quality_adapter_drives_region_selector() {
  constexpr std::size_t width = 32;
  std::array<uint32_t, width> clean{}, snow{}, output{};
  clean.fill(rgb(128));
  for (std::size_t i = 0; i < width; ++i)
    snow[i] = rgb(static_cast<uint8_t>(i % 2 ? 230 : 26));
  auto ma = valid_meta(), mb = valid_meta();
  kp::fusion::RegionSelector selector({4, 0.0f, 1});
  std::array<RegionQuality, 8> scores_a{}, scores_b{};
  std::array<float, 8> quality_a{}, quality_b{};
  std::array<uint8_t, 8> eligible_a{}, eligible_b{};
  kp::fusion::RegionFusionWorkspace workspace{scores_a, scores_b, quality_a, quality_b,
                                               eligible_a, eligible_b};
  if (!check(kp::fusion::score_and_fuse_lines(selector, clean, ma, snow, mb,
                                               {4, true}, workspace, output),
             "quality adapter rejected valid registered rows")) return false;
  for (std::size_t i = 0; i < width; ++i)
    if (!check(output[i] == clean[i], "selector did not choose the cleaner source region")) return false;

  // A second valid row reuses the same preallocated workspace without resizing or allocation.
  output.fill(0);
  if (!check(kp::fusion::score_and_fuse_lines(selector, clean, ma, snow, mb,
                                               {4, true}, workspace, output),
             "workspace could not be reused on a second row")) return false;
  for (std::size_t i = 0; i < width; ++i)
    if (!check(output[i] == clean[i], "reused workspace changed the selected source")) return false;

  for (int short_span = 0; short_span < 6; ++short_span) {
    auto bad = workspace;
    if (short_span == 0) bad.scores_a = bad.scores_a.first(7);
    if (short_span == 1) bad.scores_b = bad.scores_b.first(7);
    if (short_span == 2) bad.quality_a = bad.quality_a.first(7);
    if (short_span == 3) bad.quality_b = bad.quality_b.first(7);
    if (short_span == 4) bad.eligible_a = bad.eligible_a.first(7);
    if (short_span == 5) bad.eligible_b = bad.eligible_b.first(7);
    output.fill(0x12345678u);
    if (!check(!kp::fusion::score_and_fuse_lines(selector, clean, ma, snow, mb,
                                                  {4, true}, bad, output),
               "adapter accepted undersized scratch span")) return false;
    for (uint32_t pixel : output)
      if (!check(pixel == 0x12345678u, "undersized workspace modified output")) return false;
  }

  mb.picture_row++;
  output.fill(0xffffffffu);
  if (!check(kp::fusion::score_and_fuse_lines(selector, clean, ma, snow, mb,
                                               {4, true}, workspace, output),
             "quality adapter rejected a well-formed but ineligible pair")) return false;
  for (uint32_t pixel : output)
    if (!check(pixel == 0xff000000u, "ineligible pair did not produce safe black output")) return false;

  output.fill(0x12345678u);
  if (!check(!kp::fusion::score_and_fuse_lines(selector, clean, ma, snow, mb,
                                                {3, true}, workspace, output),
             "adapter accepted unsupported region width")) return false;
  for (uint32_t pixel : output)
    if (!check(pixel == 0x12345678u, "malformed adapter input modified output")) return false;
  return true;
}

}  // namespace

int main() {
  if (!clean_edge_beats_snow() || !noise_never_improves_score() ||
      !hard_gates() || !freshness_and_holdover_age_gates() ||
      !future_timestamp_tolerance_and_contradictory_lock() ||
      !paired_row_correspondence_gates() || !extremes_and_determinism() ||
      !bounds_and_partial_region() || !quality_adapter_drives_region_selector()) return 1;
  std::cout << "Fusion quality tests passed\n";
  return 0;
}
