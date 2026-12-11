#include "fusion_quality.h"

#include <array>
#include <cstdint>
#include <iostream>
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
  return {true, true, true, true, false, true, false, true};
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
  for (const auto &s : untouched) if (!check(s.score == 0.25f && s.eligible, "malformed input modified output")) return false;
  return true;
}
}  // namespace

int main() {
  if (!clean_edge_beats_snow() || !noise_never_improves_score() ||
      !hard_gates() || !bounds_and_partial_region()) return 1;
  std::cout << "Fusion quality tests passed\n";
  return 0;
}
