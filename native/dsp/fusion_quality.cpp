#include "fusion_quality.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace kp::fusion {
namespace {

bool fresh_and_usable(const CompletedLine &line, std::span<const uint32_t> pixels,
                      const QualityOptions &o, int width) {
  if (line.pixels == nullptr || pixels.size() < static_cast<std::size_t>(width) ||
      line.width != width || !line.samples_valid || !line.identity_valid ||
      (!line.hsync_locked && !line.holdover) || !line.source_line_time_valid ||
      !std::isfinite(line.source_line_time_estimate) || !std::isfinite(o.now_seconds) ||
      !std::isfinite(o.max_line_age_seconds) || o.max_line_age_seconds <= 0 ||
      line.source_line_time_estimate > o.now_seconds)
    return false;
  const double age = o.now_seconds - line.source_line_time_estimate;
  if (!std::isfinite(age) || age > o.max_line_age_seconds) return false;
  if (o.require_colour && !line.colour_valid) return false;
  return true;
}

unsigned luma(uint32_t rgbx) {
  const unsigned r = rgbx & 0xffu;
  const unsigned g = (rgbx >> 8) & 0xffu;
  const unsigned b = (rgbx >> 16) & 0xffu;
  return (77u * r + 150u * g + 29u * b + 128u) >> 8;
}

QualityLine score_line(const CompletedLine &line, std::span<const uint32_t> pixels,
                       const QualityOptions &o, std::size_t count) {
  QualityLine result;
  result.score.assign(count, 0.0f);
  result.eligible.assign(count, 0);
  if (!fresh_and_usable(line, pixels, o, line.width)) return result;

  const int width = line.width;
  const int region = o.region_pixels;
  const float lock_factor = line.hsync_locked ? 1.0f : 0.72f;
  for (std::size_t r = 0; r < count; ++r) {
    const int first = static_cast<int>(r) * region;
    const int last = std::min(width, first + region);
    uint64_t noise_sum = 0, detail_sum = 0, clipped = 0, samples = 0, noise_samples = 0;
    for (int x = first; x < last; ++x) {
      const unsigned y = luma(pixels[static_cast<std::size_t>(x)]);
      ++samples;
      if (y <= 4 || y >= 251) ++clipped;
      if (x > 0 && x + 1 < width) {
        const int prev = static_cast<int>(luma(pixels[static_cast<std::size_t>(x - 1)]));
        const int next = static_cast<int>(luma(pixels[static_cast<std::size_t>(x + 1)]));
        const int left = static_cast<int>(y) - prev;
        const int right = next - static_cast<int>(y);
        const unsigned gradient = static_cast<unsigned>((std::abs(left) + std::abs(right)) / 2);
        // Detail is useful edge energy, capped so random snow cannot win by variance alone.
        detail_sum += std::min(gradient, 32u);
        // Estimate noise only in locally smooth runs; strong edges are not counted as noise.
        if (std::abs(left) < 40 && std::abs(right) < 40) {
          noise_sum += static_cast<unsigned>(std::abs(2 * static_cast<int>(y) - prev - next));
          ++noise_samples;
        }
      }
    }
    if (samples == 0) continue;
    const double detail = static_cast<double>(detail_sum) / samples;
    const double noise = noise_samples ? static_cast<double>(noise_sum) / (2.0 * noise_samples) : 0.0;
    const double rail = static_cast<double>(clipped) / samples;
    // Initial, deliberately conservative weights. Replay data must calibrate these values.
    const double detail_term = std::min(detail / 18.0, 1.0);
    const double noise_term = std::min(noise / 24.0, 1.0);
    const double rail_term = std::min(rail / 0.35, 1.0);
    double score = (0.50 * (1.0 - noise_term) + 0.35 * detail_term + 0.15 * (1.0 - rail_term)) * lock_factor;
    if (!std::isfinite(score)) score = 0;
    result.score[r] = static_cast<float>(std::clamp(score, 0.0, 1.0));
    result.eligible[r] = 1;
  }
  return result;
}

} // namespace

QualityPair estimate_quality_pair(const CompletedLine &a, std::span<const uint32_t> pixels_a,
                                  const CompletedLine &b, std::span<const uint32_t> pixels_b,
                                  const QualityOptions &options) {
  QualityPair result;
  const int region = options.region_pixels;
  if (region != 2 && region != 4 && region != 8 && region != 16) return result;
  if (a.width <= 0 || a.width != b.width || a.pal != b.pal ||
      a.field_parity < 0 || a.field_parity != b.field_parity ||
      a.picture_row < 0 || a.picture_row != b.picture_row ||
      (a.pal && a.pal_v_switched != b.pal_v_switched)) return result;
  if (options.require_colour && (!a.colour_valid || !b.colour_valid)) return result;
  const std::size_t count = 1 + (static_cast<std::size_t>(a.width) - 1) / static_cast<std::size_t>(region);
  result.a = score_line(a, pixels_a, options, count);
  result.b = score_line(b, pixels_b, options, count);
  result.compatible = std::any_of(result.a.eligible.begin(), result.a.eligible.end(), [](uint8_t v){return v != 0;}) ||
                      std::any_of(result.b.eligible.begin(), result.b.eligible.end(), [](uint8_t v){return v != 0;});
  return result;
}

} // namespace kp::fusion
