// SDR FPV: arithmetic for mapping a decoder-local tracked line grid to source time.
// This is an estimate, not a measured hsync edge or a calibrated cross-device timestamp.
#pragma once

#include <bit>
#include <cmath>
#include <cstdint>
#include <optional>

namespace kp {

inline bool finite_binary64(double value) noexcept {
  constexpr uint64_t kExponentMask = 0x7ff0000000000000ULL;
  return (std::bit_cast<uint64_t>(value) & kExponentMask) != kExponentMask;
}

// blk_end is exclusive; blk_t MUST be the source-time coordinate assigned to the
// discriminator output at blk_end - 1. FrontEnd corrects this coordinate for the FM
// discriminator's interval midpoint (0.5 output sample) and FIR group delays; it is not
// an uncorrected raw-IQ bank timestamp.
//
// The distance from the last sample is represented as an integer sample count plus
// a fractional remainder. Do not pass an absolute sample coordinate as double: once
// the stream counter exceeds 2^53, double cannot preserve fractional-sample precision.
//
// Runtime integration note: FrontEnd::decode() must first convert the supplied raw-IQ
// timestamp to the discriminator-sample time convention. The active 23-tap ChannelFilter
// contributes 11 discriminator samples of group delay; at 40 MS/s the 23-tap halfband
// adds 11 raw-IQ samples as well. The FM discriminator midpoint is another 0.5 output
// sample. Keep all of these corrections with the front-end path, not here.
//
// Returns nullopt for unknown time or invalid/out-of-block coordinates.
// fractional_samples_before_last must be in [0, 1).
inline std::optional<double> tracked_line_origin_time(
    uint64_t blk_end, uint64_t whole_samples_before_last,
    double fractional_samples_before_last, double sample_rate, double blk_t) noexcept {
  if (blk_end == 0 || blk_t == 0.0 || !finite_binary64(blk_t) ||
      !finite_binary64(fractional_samples_before_last) ||
      !finite_binary64(sample_rate) || sample_rate <= 0.0)
    return std::nullopt;

  if (whole_samples_before_last >= blk_end ||
      fractional_samples_before_last < 0.0 || fractional_samples_before_last >= 1.0 ||
      (whole_samples_before_last == blk_end - 1 && fractional_samples_before_last > 0.0))
    return std::nullopt;

  const double whole_seconds = static_cast<double>(whole_samples_before_last) / sample_rate;
  const double fractional_seconds = fractional_samples_before_last / sample_rate;
  const double result = blk_t - whole_seconds - fractional_seconds;
  if (!finite_binary64(whole_seconds) || !finite_binary64(fractional_seconds) ||
      !finite_binary64(result))
    return std::nullopt;
  return result;
}


// Convert the decoder's current absolute-double PLL coordinate to the integer-distance
// representation. The PLL itself still stores an absolute double, so its fractional
// coordinate becomes unrepresentable at 2^52 samples. Refuse estimates at and beyond
// that boundary instead of emitting a timestamp with fabricated precision.
inline std::optional<double> tracked_line_origin_time_from_grid(
     uint64_t blk_end, double line_grid_sample, double sample_rate, double blk_t) noexcept {
   constexpr uint64_t kMaxExactInteger = uint64_t{1} << 52;
   if (blk_end == 0 || blk_end > kMaxExactInteger || !finite_binary64(line_grid_sample) ||
       line_grid_sample < 0.0 || !finite_binary64(sample_rate) || sample_rate <= 0.0)
     return std::nullopt;

   double whole_part = 0.0;
   const double fractional_part = std::modf(line_grid_sample, &whole_part);
   if (whole_part < 0.0 || whole_part >= static_cast<double>(blk_end)) return std::nullopt;
   const uint64_t whole_grid_sample = static_cast<uint64_t>(whole_part);
   const uint64_t last_sample = blk_end - 1;
   if (whole_grid_sample > last_sample) return std::nullopt;

   uint64_t whole_samples_before_last = last_sample - whole_grid_sample;
   double fractional_samples_before_last = 0.0;
   if (fractional_part > 0.0) {
     if (whole_samples_before_last == 0) return std::nullopt;
     --whole_samples_before_last;
     fractional_samples_before_last = 1.0 - fractional_part;
   }
   return tracked_line_origin_time(blk_end, whole_samples_before_last,
                                   fractional_samples_before_last, sample_rate, blk_t);
 }

}  // namespace kp
