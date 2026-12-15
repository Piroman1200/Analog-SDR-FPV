#include "fusion_quality.h"
#include "fusion.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace kp::fusion {
namespace {

bool finite_binary64(double value) noexcept {
  constexpr uint64_t kExponentMask = 0x7ff0000000000000ULL;
  return (std::bit_cast<uint64_t>(value) & kExponentMask) != kExponentMask;
}

bool supported_region(int width) noexcept {
  return width == 2 || width == 4 || width == 8 || width == 16;
}

bool valid_options(const QualityOptions &o) noexcept {
  return supported_region(o.region_pixels) && finite_binary64(o.now_seconds) &&
      finite_binary64(o.max_line_age_seconds) && o.max_line_age_seconds > 0.0 &&
      finite_binary64(o.max_holdover_age_seconds) && o.max_holdover_age_seconds > 0.0 &&
      finite_binary64(o.max_future_skew_seconds) && o.max_future_skew_seconds >= 0.0;
}

bool eligible_metadata(const LineQualityMetadata &m, const QualityOptions &o) noexcept {
  // A line cannot simultaneously be directly locked and in holdover. Treat contradictory
  // metadata as invalid rather than allowing it to receive the stronger direct-lock score.
  if (!m.samples_valid || !m.identity_valid || !m.registration_valid ||
      (!m.sync_locked && !m.holdover) || (m.sync_locked && m.holdover) ||
      (o.require_colour && !m.colour_valid) ||
      (o.require_colour && m.pal && !m.pal_v_switch_compatible) ||
      !m.source_line_time_valid || !finite_binary64(m.source_line_time_seconds))
    return false;

  const double signed_age = o.now_seconds - m.source_line_time_seconds;
  if (!finite_binary64(signed_age) || signed_age < -o.max_future_skew_seconds ||
      signed_age > o.max_line_age_seconds)
    return false;

  if (!m.sync_locked) {
    if (!finite_binary64(m.holdover_age_seconds) || m.holdover_age_seconds < 0.0 ||
        m.holdover_age_seconds > o.max_holdover_age_seconds)
      return false;
  }
  return true;
}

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

std::size_t region_count(std::size_t width, int region_pixels) noexcept {
  return 1 + (width - 1) / static_cast<std::size_t>(region_pixels);
}

void invalidate(std::span<RegionQuality> output) noexcept {
  for (auto &q : output) q = RegionQuality{0.0f, false};
}

}  // namespace

bool score_line_regions(std::span<const uint32_t> pixels,
                        const LineQualityMetadata &metadata,
                        const QualityOptions &options,
                        std::span<RegionQuality> output) noexcept {
  if (pixels.size() < 3 || !valid_options(options)) return false;
  const std::size_t region = static_cast<std::size_t>(options.region_pixels);
  const std::size_t count = region_count(pixels.size(), options.region_pixels);
  if (output.size() != count) return false;

  if (!eligible_metadata(metadata, options)) {
    invalidate(output);
    return true;
  }

  for (std::size_t r = 0; r < count; ++r) {
    const std::size_t x0 = r * region;
    const std::size_t x1 = std::min(pixels.size(), x0 + region);
    const std::size_t halo0 = x0 == 0 ? 0 : x0 - 1;
    const std::size_t halo1 = std::min(pixels.size(), x1 + 1);
    const std::size_t first_gradient = std::max<std::size_t>(1, halo0 + 1);

    uint64_t curvature_sum = 0;
    uint64_t gradient_sum = 0;
    std::size_t gradient_count = 0;
    std::size_t curvature_count = 0;
    std::size_t sign_changes = 0;
    std::size_t rail_count = 0;
    int previous_sign = 0;
    int previous_previous = -1;
    int previous = -1;

    // One rolling luma pass per region (plus its one-pixel halo). The old implementation
    // recomputed luma separately for rails, gradients and curvature, multiplying hot-path
    // pixel reads. Curvature is accumulated when its right-hand sample arrives.
    for (std::size_t x = halo0; x < halo1; ++x) {
      const int current = static_cast<int>(luma(pixels, x));
      if (x >= x0 && x < x1 && (current <= 2 || current >= 253)) ++rail_count;

      if (x >= first_gradient) {
        const int gradient = current - previous;
        gradient_sum += static_cast<uint64_t>(std::abs(gradient));
        ++gradient_count;
        const int sign = gradient > 3 ? 1 : (gradient < -3 ? -1 : 0);
        if (sign != 0) {
          if (previous_sign != 0 && sign != previous_sign) ++sign_changes;
          previous_sign = sign;
        }
      }

      if (x > first_gradient) {
        curvature_sum += static_cast<uint64_t>(
            std::abs(previous_previous - 2 * previous + current));
        ++curvature_count;
      }
      previous_previous = previous;
      previous = current;
    }

    const double n = static_cast<double>(std::max<std::size_t>(1, x1 - x0));
    // Second difference responds strongly to random snow, while a coherent edge has
    // comparatively few high-curvature samples. This remains a low-cost proxy, not a
    // calibrated noise model; temporal smoothing in RegionSelector suppresses score flicker.
    const float noise = static_cast<float>(static_cast<double>(curvature_sum) /
        (4.0 * static_cast<double>(std::max<std::size_t>(1, curvature_count))));
    const float noise_score = clamp01(1.0f - noise / 24.0f);

    const float coherence = gradient_count > 1
        ? clamp01(1.0f - static_cast<float>(sign_changes) /
                            static_cast<float>(gradient_count - 1))
        : 1.0f;
    const float mean_gradient = static_cast<float>(static_cast<double>(gradient_sum) /\n        static_cast<double>(std::max<std::size_t>(1, gradient_count)));
    const float detail_score = clamp01((mean_gradient / 24.0f) * coherence);

    const float rail_fraction = static_cast<float>(static_cast<double>(rail_count) / n);
    const float rail_score = clamp01(1.0f - 0.5f * rail_fraction);
    const float sync_score = metadata.sync_locked ? 1.0f :
        0.55f * (1.0f - static_cast<float>(metadata.holdover_age_seconds /
                                           options.max_holdover_age_seconds));

    // Initial weights for replay experiments. Eligibility remains a hard gate.
    const float score = clamp01(0.40f * sync_score + 0.35f * noise_score +
                                0.15f * detail_score + 0.10f * rail_score);
    output[r] = RegionQuality{score, true};
  }
  return true;
}

bool score_line_pair_regions(std::span<const uint32_t> pixels_a,
                             const LineQualityMetadata &metadata_a,
                             std::span<const uint32_t> pixels_b,
                             const LineQualityMetadata &metadata_b,
                             const QualityOptions &options,
                             std::span<RegionQuality> output_a,
                             std::span<RegionQuality> output_b) noexcept {
  if (pixels_a.size() < 3 || pixels_a.size() != pixels_b.size() || !valid_options(options))
    return false;
  const std::size_t count = region_count(pixels_a.size(), options.region_pixels);
  if (output_a.size() != count || output_b.size() != count) return false;

  // Publishing into overlapping result spans would corrupt one source's scores with the
  // other source's results. Reject this malformed workspace before modifying either span.
  const std::less<const RegionQuality *> less;
  if (less(output_a.data(), output_b.data() + count) &&
      less(output_b.data(), output_a.data() + count))
    return false;

  const bool correspondence_valid = metadata_a.pal == metadata_b.pal &&
      metadata_a.field_parity >= 0 && metadata_a.field_parity == metadata_b.field_parity &&
      metadata_a.picture_row >= 0 && metadata_a.picture_row == metadata_b.picture_row &&
      (!metadata_a.pal || !options.require_colour || (metadata_a.pal_v_switch_compatible &&
                           metadata_b.pal_v_switch_compatible &&
                           metadata_a.pal_v_switched == metadata_b.pal_v_switched));
  if (!correspondence_valid) {
    invalidate(output_a);
    invalidate(output_b);
    return true;
  }

  const bool valid_a = eligible_metadata(metadata_a, options);
  const bool valid_b = eligible_metadata(metadata_b, options);
  if (!valid_a || !valid_b) {
    if (!valid_a) invalidate(output_a);
    else score_line_regions(pixels_a, metadata_a, options, output_a);
    if (!valid_b) invalidate(output_b);
    else score_line_regions(pixels_b, metadata_b, options, output_b);
    return true;
  }

  return score_line_regions(pixels_a, metadata_a, options, output_a) &&
         score_line_regions(pixels_b, metadata_b, options, output_b);
}

bool score_and_fuse_lines(RegionSelector &selector,
                          std::span<const uint32_t> pixels_a,
                          const LineQualityMetadata &metadata_a,
                          std::span<const uint32_t> pixels_b,
                          const LineQualityMetadata &metadata_b,
                          const QualityOptions &options,
                          RegionFusionWorkspace workspace,
                          std::span<uint32_t> output) {
  if (pixels_a.size() < 3 || pixels_a.size() != pixels_b.size() ||
      output.size() != pixels_a.size() || !valid_options(options))
    return false;

  const std::size_t count = region_count(pixels_a.size(), options.region_pixels);
  if (workspace.scores_a.size() < count || workspace.scores_b.size() < count ||
      workspace.quality_a.size() < count || workspace.quality_b.size() < count ||
      workspace.eligible_a.size() < count || workspace.eligible_b.size() < count)
    return false;

  const auto scores_a = workspace.scores_a.first(count);
  const auto scores_b = workspace.scores_b.first(count);
  const auto quality_a = workspace.quality_a.first(count);
  const auto quality_b = workspace.quality_b.first(count);
  const auto eligible_a = workspace.eligible_a.first(count);
  const auto eligible_b = workspace.eligible_b.first(count);
  if (!score_line_pair_regions(pixels_a, metadata_a, pixels_b, metadata_b,
                               options, scores_a, scores_b))
    return false;

  for (std::size_t i = 0; i < count; ++i) {
    quality_a[i] = scores_a[i].score;
    quality_b[i] = scores_b[i].score;
    eligible_a[i] = scores_a[i].eligible ? 1u : 0u;
    eligible_b[i] = scores_b[i].eligible ? 1u : 0u;
  }
  return selector.fuse(SourceLine{pixels_a, quality_a, eligible_a},
                       SourceLine{pixels_b, quality_b, eligible_b}, output);
}

}  // namespace kp::fusion
