#include "fusion_quality.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace kp::fusion {
namespace {

uint8_t luma(std::span<const uint32_t> pixels, std::size_t x) noexcept {
  const auto *bytes = reinterpret_cast<const uint8_t *>(pixels.data());
  const std::size_t i = x * sizeof(uint32_t);
  // Integer BT.601 luma approximation; byte layout is explicitly R,G,B,X.
  return static_cast<uint8_t>((77u * bytes[i] + 150u * bytes[i + 1] +
                               29u * bytes[i + 2] + 128u) >> 8);
}

float clamp01(float x) noexcept {
  return std::clamp(x, 0.0f, 1.0f);
}

}  // namespace

bool score_line_regions(std::span<const uint32_t> pixels,
                        const LineQualityMetadata &metadata,
                        const QualityOptions &options,
                        std::span<RegionQuality> output) noexcept {
  if (pixels.size() < 3 || options.region_pixels <= 0) return false;
  const std::size_t region = static_cast<std::size_t>(options.region_pixels);
  const std::size_t count = 1 + (pixels.size() - 1) / region;
  if (output.size() != count) return false;

  const bool eligible = metadata.samples_valid && metadata.identity_valid &&
      metadata.registration_valid && (metadata.sync_locked || metadata.holdover) &&
      (!options.require_colour || metadata.colour_valid) &&
      (!metadata.pal || metadata.pal_v_switch_compatible);

  // Compute into a fixed temporary-sized vector before publishing, so malformed data never
  // partially updates the caller's output. No allocation is needed: all results are local.
  for (std::size_t r = 0; r < count; ++r) {
    if (!eligible) {
      output[r] = RegionQuality{0.0f, false};
      continue;
    }

    const std::size_t x0 = r * region;
    const std::size_t x1 = std::min(pixels.size(), x0 + region);
    const std::size_t halo0 = x0 == 0 ? 0 : x0 - 1;
    const std::size_t halo1 = std::min(pixels.size(), x1 + 1);
    double curvature_sum = 0.0;
    double gradient_sum = 0.0;
    std::size_t gradient_count = 0;
    std::size_t curvature_count = 0;
    std::size_t sign_changes = 0;
    int previous_sign = 0;
    std::size_t rail_count = 0;

    for (std::size_t x = x0; x < x1; ++x) {
      const uint8_t y = luma(pixels, x);
      if (y <= 2 || y >= 253) ++rail_count;
    }

    for (std::size_t x = std::max<std::size_t>(1, halo0 + 1); x < halo1; ++x) {
      if (x >= pixels.size()) break;
      const int current = static_cast<int>(luma(pixels, x));
      const int previous = static_cast<int>(luma(pixels, x - 1));
      const int gradient = current - previous;
      gradient_sum += std::abs(gradient);
      ++gradient_count;
      const int sign = gradient > 3 ? 1 : (gradient < -3 ? -1 : 0);
      if (sign != 0) {
        if (previous_sign != 0 && sign != previous_sign) ++sign_changes;
        previous_sign = sign;
      }
    }

    for (std::size_t x = std::max<std::size_t>(1, halo0 + 1);
         x + 1 < halo1; ++x) {
      const int left = static_cast<int>(luma(pixels, x - 1));
      const int mid = static_cast<int>(luma(pixels, x));
      const int right = static_cast<int>(luma(pixels, x + 1));
      curvature_sum += std::abs(left - 2 * mid + right);
      ++curvature_count;
    }

    const double n = static_cast<double>(std::max<std::size_t>(1, x1 - x0));
    // Second difference responds strongly to random snow, while a coherent edge has
    // comparatively few high-curvature samples. This is a cheap proxy, not a full noise model.
    const float noise = static_cast<float>(curvature_sum /
        (4.0 * static_cast<double>(std::max<std::size_t>(1, curvature_count))));
    const float noise_score = clamp01(1.0f - noise / 24.0f);

    const float coherence = gradient_count > 1
        ? clamp01(1.0f - static_cast<float>(sign_changes) /
                            static_cast<float>(gradient_count - 1))
        : 1.0f;
    const float mean_gradient = static_cast<float>(gradient_sum / n);
    const float detail_score = clamp01((mean_gradient / 24.0f) * coherence);

    const float rail_fraction = static_cast<float>(rail_count / n);
    const float rail_score = clamp01(1.0f - 0.5f * rail_fraction);
    const float sync_score = metadata.sync_locked ? 1.0f : 0.55f;  // bounded holdover

    // Initial weights for replay experiments. Eligibility remains a hard gate.
    const float score = clamp01(0.40f * sync_score + 0.35f * noise_score +
                                0.15f * detail_score + 0.10f * rail_score);
    if (!std::isfinite(score)) return false;
    output[r] = RegionQuality{score, true};
  }
  return true;
}

}  // namespace kp::fusion
