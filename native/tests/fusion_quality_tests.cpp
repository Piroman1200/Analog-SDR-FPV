#include "fusion_quality.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>

namespace {
bool check(bool ok, const char *why) { if (!ok) std::cerr << "FAIL: " << why << '\n'; return ok; }
kp::CompletedLine metadata(const uint32_t *p, bool pal = false) {
  kp::CompletedLine m{}; m.pixels = p; m.width = 67; m.pal = pal; m.field_parity = 0;
  m.picture_row = 42; m.identity_valid = true; m.samples_valid = true; m.hsync_locked = true;
  m.colour_valid = true; m.source_line_time_valid = true; m.source_line_time_estimate = 9.99;
  return m;
}
}
int main() {
  constexpr int width = 67;
  std::vector<uint32_t> clean(width), noisy(width), flat(width, 0xff808080u);
  for (int x = 0; x < width; ++x) {
    const int y = x < width / 2 ? 48 : 208;
    clean[x] = 0xff000000u | (static_cast<uint32_t>(y) * 0x010101u);
    // Deterministic high-frequency snow over the same broad scene.
    const int n = ((x * 73 + 19) % 31) - 15;
    const int v = std::clamp(y + n, 0, 255);
    noisy[x] = 0xff000000u | (static_cast<uint32_t>(v) * 0x010101u);
  }
  auto a = metadata(clean.data()), b = metadata(noisy.data());
  kp::fusion::QualityOptions options{}; options.region_pixels = 8; options.now_seconds = 10.0;
  auto pair = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
  if (!check(pair.compatible, "valid NTSC pair rejected") ||
      !check(pair.a.score.size() == 9 && pair.a.eligible.size() == 9, "wrong region count")) return 1;
  for (std::size_t i = 0; i < pair.a.score.size(); ++i) {
    if (!check(pair.a.eligible[i] && pair.b.eligible[i], "valid candidate marked ineligible") ||
        !check(std::isfinite(pair.a.score[i]) && pair.a.score[i] >= 0 && pair.a.score[i] <= 1,
               "score outside finite [0,1]")) return 1;
  }
  if (!check(pair.a.score[4] > pair.b.score[4], "clean edge region did not beat random snow") ||
      !check(pair.a.score[0] > pair.b.score[0], "clean flat region did not beat random snow")) return 1;

  // More noise on a flat scene must not improve the score.
  auto flat_meta = metadata(flat.data());
  auto flat_pair = kp::fusion::estimate_quality_pair(flat_meta, flat, b, noisy, options);
  if (!check(flat_pair.a.score[0] > flat_pair.b.score[0], "noise improved quality over a flat source")) return 1;

  // Rail extremes and holdover remain finite; direct lock is preferred.
  std::vector<uint32_t> black(width, 0xff000000u), white(width, 0xffffffffu);
  auto black_pair = kp::fusion::estimate_quality_pair(metadata(black.data()), black,
                                                        metadata(white.data()), white, options);
  for (float s : black_pair.a.score) if (!check(std::isfinite(s) && s >= 0 && s <= 1, "black score invalid")) return 1;
  for (float s : black_pair.b.score) if (!check(std::isfinite(s) && s >= 0 && s <= 1, "white score invalid")) return 1;
  auto held = metadata(noisy.data()); held.hsync_locked = false; held.holdover = true;
  auto hold_pair = kp::fusion::estimate_quality_pair(a, clean, held, noisy, options);
  if (!check(hold_pair.a.score[0] > hold_pair.b.score[0], "direct lock was not preferred over holdover")) return 1;

  // Invalid sync/sample/colour and stale source metadata are hard per-source gates.
  b.hsync_locked = false; b.holdover = false;
  pair = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
  if (!check(pair.a.eligible[0] && !pair.b.eligible[0], "unlocked source was not rejected independently")) return 1;
  b = metadata(noisy.data()); b.samples_valid = false;
  pair = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
  if (!check(!pair.b.eligible[0], "missing samples were accepted")) return 1;
  b = metadata(noisy.data()); b.colour_valid = false;
  pair = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
  if (!check(!pair.b.eligible[0] && pair.a.eligible[0], "invalid colour did not gate only its source")) return 1;
  b = metadata(noisy.data()); b.source_line_time_estimate = 9.0;
  pair = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
  if (!check(!pair.b.eligible[0], "stale source line was accepted")) return 1;

  // Standard/row/parity and PAL V-switch mismatch invalidate the pair.
  b = metadata(noisy.data()); b.pal = true;
  if (!check(!kp::fusion::estimate_quality_pair(a, clean, b, noisy, options).compatible,
             "PAL/NTSC mismatch accepted")) return 1;
  a = metadata(clean.data(), true); b = metadata(noisy.data(), true); b.pal_v_switched = true;
  if (!check(!kp::fusion::estimate_quality_pair(a, clean, b, noisy, options).compatible,
             "PAL V-switch mismatch accepted")) return 1;
  b = metadata(noisy.data(), true); b.picture_row++;
  if (!check(!kp::fusion::estimate_quality_pair(a, clean, b, noisy, options).compatible,
             "row mismatch accepted")) return 1;

  // Partial final regions and all supported widths remain finite and deterministic.
  for (int region : {2, 4, 8, 16}) {
    options.region_pixels = region; b = metadata(noisy.data(), true); a = metadata(clean.data(), true);
    const auto first = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
    const auto again = kp::fusion::estimate_quality_pair(a, clean, b, noisy, options);
    if (!check(first.a.score.size() == static_cast<std::size_t>((width + region - 1) / region),
               "partial-region count incorrect")) return 1;
    if (!check(first.a.score == again.a.score, "scoring is not deterministic")) return 1;
    for (float s : first.a.score) if (!check(std::isfinite(s) && s >= 0 && s <= 1, "bad score")) return 1;
  }
  options.region_pixels = 3;
  if (!check(!kp::fusion::estimate_quality_pair(a, clean, b, noisy, options).compatible,
             "unsupported region width accepted")) return 1;
  std::cout << "Fusion quality tests passed\n";
  return 0;
}
