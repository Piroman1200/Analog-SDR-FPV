// SDR FPV: arithmetic for mapping a decoder-local tracked line grid to source time.
// This is an estimate, not a measured hsync edge or a calibrated cross-device timestamp.
#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace kp {

// blk_end is exclusive; blk_t MUST be the time of discriminator sample blk_end - 1,
// not an uncorrected raw-IQ bank timestamp.
//
// The distance from the last sample is represented as an integer sample count plus
// a fractional remainder. Do not pass an absolute sample coordinate as double: once
// the stream counter exceeds 2^53, double cannot preserve fractional-sample precision.
//
// Runtime integration note: Radio::on_bank() currently timestamps the last raw-IQ sample,
// while FrontEnd::demod() adds FIR group delay. With the active 23-tap ChannelFilter path,
// its alignment delay is 11 discriminator samples (0.55 us) at 20 MS/s. At 40 MS/s,
// the 23-tap halfband adds 11 raw samples (0.275 us) before the 20 MS/s discriminator
// path, for 0.825 us total when that ChannelFilter path is active. Callers must either
// convert blk_t to discriminator-sample time before calling this helper, or carry the
// known path delay into cross-source offset calibration. Revisit this correction if the
// configured filter/decimation path changes.
//
// Returns nullopt for unknown time or invalid/out-of-block coordinates.
// fractional_samples_before_last must be in [0, 1).
inline std::optional<double> tracked_line_origin_time(
    uint64_t blk_end, uint64_t whole_samples_before_last,
    double fractional_samples_before_last, double sample_rate, double blk_t) noexcept {
  if (blk_end == 0 || blk_t == 0.0 || !std::isfinite(blk_t) ||
      !std::isfinite(fractional_samples_before_last) ||
      !std::isfinite(sample_rate) || sample_rate <= 0.0)
    return std::nullopt;

  if (whole_samples_before_last >= blk_end ||
      fractional_samples_before_last < 0.0 || fractional_samples_before_last >= 1.0 ||
      (whole_samples_before_last == blk_end - 1 && fractional_samples_before_last > 0.0))
    return std::nullopt;

  const double whole_seconds = static_cast<double>(whole_samples_before_last) / sample_rate;
  const double fractional_seconds = fractional_samples_before_last / sample_rate;
  const double result = blk_t - whole_seconds - fractional_seconds;
  if (!std::isfinite(whole_seconds) || !std::isfinite(fractional_seconds) ||
      !std::isfinite(result))
    return std::nullopt;
  return result;
}

}  // namespace kp
