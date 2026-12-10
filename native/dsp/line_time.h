// SDR FPV: arithmetic for mapping a decoder-local tracked line grid to source time.
// This is an estimate, not a measured hsync edge or a calibrated cross-device timestamp.
#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace kp {

// blk_end is exclusive; blk_t is the time of discriminator sample blk_end - 1.
// line_grid_sample is the decoder's tracked (possibly fractional) sample coordinate.
// Returns nullopt for unknown time or invalid/out-of-block coordinates.
inline std::optional<double> tracked_line_origin_time(uint64_t blk_end, double line_grid_sample,
                                                       double sample_rate, double blk_t) noexcept {
  if (blk_end == 0 || blk_t == 0.0 || !std::isfinite(blk_t) ||
      !std::isfinite(line_grid_sample) || !std::isfinite(sample_rate) || sample_rate <= 0.0)
    return std::nullopt;

  const double last_sample = static_cast<double>(blk_end - 1);
  if (line_grid_sample < 0.0 || line_grid_sample > last_sample) return std::nullopt;

  const double samples_before_last = last_sample - line_grid_sample;
  return blk_t - samples_before_last / sample_rate;
}

}  // namespace kp
