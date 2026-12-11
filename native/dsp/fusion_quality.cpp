#include "fusion_quality.h"

#include <algorithm>
#include <cmath>

namespace kp::fusion {
namespace {
bool fresh_and_usable(const CompletedLine &line, std::span<const uint32_t> pixels,
                      const QualityOptions &o, int width) {
  if (!line.pixels || pixels.size() < static_cast<std::size_t>(width) || line.width != width ||
      !line.samples_valid || !line.identity_valid || (!line.hsync_locked && !line.holdover) ||
      !line.source_line_time_valid || !std::isfinite(line.source_line_time_estimate) ||
      !std::isfinite(o.now_seconds) || !std::isfinite(o.max_line_age_seconds) ||
      o.max_line_age_seconds <= 0 || line.source_line_time_estimate > o.now_seconds) return false;
  if (o.now_seconds - line.source_line_time_estimate > o.max_line_age_seconds) return false;
  return !o.require_colour || line.colour_valid;
}
unsigned luma(uint32_t p) {
  const unsigned r = p & 255u, g = (p >> 8) & 255u, b = (p >> 16) & 255u;
  return (77u * r + 150u * g + 29u * b + 128u) >> 8;
}
QualityLine score_line(const CompletedLine &line, std::span<const uint32_t> pixels,
                       const QualityOptions &o, std::size_t count) {
  QualityLine out{std::vector<float>(count, 0.0f), std::vector<uint8_t>(count, 0)};
  if (!fresh_and_usable(line, pixels, o, line.width)) return out;
  const int width = line.width, region = o.region_pixels;
  std::vector<uint8_t> lumas(static_cast<std::size_t>(width));
  for (int x = 0; x < width; ++x) lumas[static_cast<std::size_t>(x)] = static_cast<uint8_t>(luma(pixels[static_cast<std::size_t>(x)]));
  const double lock_factor = line.hsync_locked ? 1.0 : 0.72; // Holdover is usable but scores lower.
  for (std::size_t r = 0; r < count; ++r) {
    const int first = static_cast<int>(r) * region, last = std::min(width, first + region);
    uint64_t noise_sum = 0, detail_sum = 0, clipped = 0, samples = 0, noise_samples = 0;
    for (int x = first; x < last; ++x) {
      const unsigned y = lumas[static_cast<std::size_t>(x)];
      ++samples;
      if (y <= 4 || y >= 251) ++clipped;
      if (x > 0 && x + 1 < width) {
        const int prev = static_cast<int>(lumas[static_cast<std::size_t>(x - 1)]);
        const int next = static_cast<int>(lumas[static_cast<std::size_t>(x + 1)]);
        const int left = static_cast<int>(y) - prev, right = next - static_cast<int>(y);
        const int abs_left = std::abs(left), abs_right = std::abs(right);
        const bool coherent = left == 0 || right == 0 || ((left < 0) == (right < 0));
        // Count coherent ramps and one-sided edge transitions; alternating snow is not useful detail.
        if (coherent) {
          const unsigned gradient = static_cast<unsigned>((abs_left + abs_right) / 2);
          detail_sum += std::min(gradient, 32u);
        } else if ((abs_left >= 40) != (abs_right >= 40)) {
          detail_sum += std::min(static_cast<unsigned>(std::max(abs_left, abs_right)), 64u);
        }
        // Smooth-run second differences estimate noise without charging strong edges as noise.
        if (abs_left < 40 && abs_right < 40) {
          noise_sum += static_cast<unsigned>(std::abs(2 * static_cast<int>(y) - prev - next));
          ++noise_samples;
        }
      }
    }
    if (!samples) continue;
    const double detail = static_cast<double>(detail_sum) / samples;
    const double noise = noise_samples ? static_cast<double>(noise_sum) / (2.0 * noise_samples) : 0.0;
    const double rail = static_cast<double>(clipped) / samples;
    // Initial tunable weights, not calibrated constants: noise 50%, detail 35%, rail proxy 15%.
    const double raw = 0.50 * (1.0 - std::min(noise / 24.0, 1.0)) +
                       0.35 * std::min(detail / 18.0, 1.0) +
                       0.15 * (1.0 - std::min(rail / 0.35, 1.0));
    out.score[r] = static_cast<float>(std::isfinite(raw) ? std::clamp(raw * lock_factor, 0.0, 1.0) : 0.0);
    out.eligible[r] = 1;
  }
  return out;
}
} // namespace

QualityPair estimate_quality_pair(const CompletedLine &a, std::span<const uint32_t> pa,
                                  const CompletedLine &b, std::span<const uint32_t> pb,
                                  const QualityOptions &o) {
  QualityPair out;
  if (o.region_pixels != 2 && o.region_pixels != 4 && o.region_pixels != 8 && o.region_pixels != 16) return out;
  if (a.width <= 0 || a.width != b.width || a.pal != b.pal || a.field_parity < 0 ||
      a.field_parity != b.field_parity || a.picture_row < 0 || a.picture_row != b.picture_row ||
      (a.pal && a.pal_v_switched != b.pal_v_switched)) return out;
  const auto count = 1 + (static_cast<std::size_t>(a.width) - 1) / static_cast<std::size_t>(o.region_pixels);
  out.a = score_line(a, pa, o, count);
  out.b = score_line(b, pb, o, count);
  out.compatible = std::any_of(out.a.eligible.begin(), out.a.eligible.end(), [](uint8_t v) { return v != 0; }) ||
                   std::any_of(out.b.eligible.begin(), out.b.eligible.end(), [](uint8_t v) { return v != 0; });
  return out;
}
} // namespace kp::fusion
