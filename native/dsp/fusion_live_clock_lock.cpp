#include "fusion_live_clock_lock.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace kp {
namespace {
inline double luminance(uint32_t p) noexcept {
  // FusionLineRecord stores RGBX pixels as 0xXXBBGGRR. Keep the same
  // red/green/blue weighting and byte order as register_decoded_lines().
  const double r = static_cast<double>(p & 255u);
  const double g = static_cast<double>((p >> 8) & 255u);
  const double b = static_cast<double>((p >> 16) & 255u);
  return (77.0 * r + 150.0 * g + 29.0 * b) / 256.0;
}
}

void FusionLiveClockLock::reset() noexcept {
  _count = _next = 0;
  _generation_known = _last_pair_known = _fit_valid = false;
  _last_a_time = _last_b_time = _last_observation_now = 0;
  _reference_s = _offset_s = _drift_ppm = _residual_rms_s = _last_correlation = 0;
}

bool FusionLiveClockLock::correlate(const FusionLineRecord &a, const FusionLineRecord &b,
                                    double &score, double &margin) const noexcept {
  score = margin = 0;
  if (a.width != b.width || a.width < 96 || a.width > kFusionLineMaxWidth) return false;
  // Convert each pixel to luminance once, then reuse it for every candidate shift.
  std::array<double, kFusionLineMaxWidth> luma_a{}, luma_b{};
  for (int x = 0; x < a.width; ++x) {
    luma_a[static_cast<size_t>(x)] = luminance(a.pixels[static_cast<size_t>(x)]);
    luma_b[static_cast<size_t>(x)] = luminance(b.pixels[static_cast<size_t>(x)]);
  }
  const int radius = std::clamp(_config.maximum_horizontal_shift, 1, 24);
  std::array<double, 49> correlations{};
  correlations.fill(-2.0);
  constexpr int stride = 2;
  for (int shift = -radius; shift <= radius; ++shift) {
    const int begin = std::max(0, -shift);
    const int end = std::min(a.width, b.width - shift);
    if (end - begin < 80) continue;
    double ma = 0, mb = 0;
    int n = 0;
    for (int x = begin; x < end; x += stride) {
      ma += luma_a[static_cast<size_t>(x)];
      mb += luma_b[static_cast<size_t>(x + shift)];
      ++n;
    }
    if (n < 32) continue;
    ma /= n; mb /= n;
    double covariance = 0, va = 0, vb = 0;
    for (int x = begin; x < end; x += stride) {
      const double da = luma_a[static_cast<size_t>(x)] - ma;
      const double db = luma_b[static_cast<size_t>(x + shift)] - mb;
      covariance += da * db; va += da * da; vb += db * db;
    }
    if (va < 1e-6 || vb < 1e-6) continue;
    correlations[static_cast<size_t>(shift + radius)] = covariance / std::sqrt(va * vb);
  }

  double best = -2.0;
  int best_shift = 0;
  for (int shift = -radius; shift <= radius; ++shift) {
    const double corr = correlations[static_cast<size_t>(shift + radius)];
    if (corr > best) { best = corr; best_shift = shift; }
  }
  if (best < -1.0) return false;

  // Adjacent shifts are not independent peaks: natural video edges and smooth
  // luminance transitions make their correlations nearly identical. Compare the
  // winner with the next distinct peak outside its immediate +/-1-pixel lobe.
  double second = -1.0;
  for (int shift = -radius; shift <= radius; ++shift) {
    if (std::abs(shift - best_shift) <= 1) continue;
    second = std::max(second, correlations[static_cast<size_t>(shift + radius)]);
  }
  score = best;
  margin = best - second;
  return best >= _config.minimum_correlation && margin >= _config.minimum_peak_margin;
}

bool FusionLiveClockLock::observe(const FusionLineRecord &a, const FusionLineRecord &b,
                                  double now_s) noexcept {
  if (!std::isfinite(now_s) || !a.valid || !b.valid || !a.hsync_locked || !b.hsync_locked ||
      a.holdover || b.holdover || !a.samples_valid || !b.samples_valid ||
      a.pal != b.pal || a.field_parity != b.field_parity ||
      a.picture_row != b.picture_row || a.pal_v_switched != b.pal_v_switched ||
      a.width != b.width || a.width < 96 || a.width > kFusionLineMaxWidth ||
      !std::isfinite(a.source_time_s) || !std::isfinite(b.source_time_s))
    return false;

  if (!_generation_known || _a_input_generation != a.input_generation ||
      _a_decoder_generation != a.decoder_generation ||
      _b_input_generation != b.input_generation ||
      _b_decoder_generation != b.decoder_generation) {
    _count = _next = 0;
    _fit_valid = false;
    _reference_s = _offset_s = _drift_ppm = _residual_rms_s = _last_correlation = 0;
    _generation_known = true;
    _a_input_generation = a.input_generation; _a_decoder_generation = a.decoder_generation;
    _b_input_generation = b.input_generation; _b_decoder_generation = b.decoder_generation;
    _last_pair_known = false;
  }
  // A long interruption invalidates the fit window; do not silently relock from stale
  // pre-interruption samples after the holdover deadline has elapsed.
  if (_last_pair_known && (!std::isfinite(now_s) ||
      now_s < _last_observation_now ||
      now_s - _last_observation_now > _config.maximum_holdover_s)) {
    _count = _next = 0;
    _fit_valid = false;
    _reference_s = _offset_s = _drift_ppm = _residual_rms_s = _last_correlation = 0;
    _last_pair_known = false;
  }
  // Queue heads can be presented repeatedly by the runtime. Count each row correspondence once.
  if (_last_pair_known && (a.source_time_s <= _last_a_time || b.source_time_s <= _last_b_time))
    return false;
  // CompletedLine may arrive at the full PAL/NTSC line rate (~15.6 krows/s).
  // Subsample correspondences in wall time so the fixed rolling window spans enough
  // time to estimate drift instead of containing only adjacent lines from one field.
  if (_last_pair_known &&
      now_s - _last_observation_now < _config.minimum_observation_interval_s)
    return false;

  double correlation = 0, margin = 0;
  if (!correlate(a, b, correlation, margin)) return false;
  const double delta = b.source_time_s - a.source_time_s;
  if (!std::isfinite(delta) || std::abs(delta) > 0.25) return false;

  _observations[_next] = {a.source_time_s, delta, correlation};
  _next = (_next + 1) % _observations.size();
  if (_count < _observations.size()) ++_count;
  _last_a_time = a.source_time_s; _last_b_time = b.source_time_s;
  _last_pair_known = true;
  _last_observation_now = now_s;
  _last_correlation = correlation;
  fit();
  return true;
}

void FusionLiveClockLock::fit() noexcept {
  _fit_valid = false;
  if (_count < 2) return;
  double mean_x = 0, mean_y = 0;
  for (size_t i = 0; i < _count; ++i) {
    mean_x += _observations[i].a_time;
    mean_y += _observations[i].delta;
  }
  mean_x /= static_cast<double>(_count);
  mean_y /= static_cast<double>(_count);
  double xx = 0, xy = 0, min_x = std::numeric_limits<double>::infinity();
  double max_x = -min_x;
  for (size_t i = 0; i < _count; ++i) {
    const double x = _observations[i].a_time - mean_x;
    xx += x*x; xy += x*(_observations[i].delta - mean_y);
    min_x = std::min(min_x, _observations[i].a_time);
    max_x = std::max(max_x, _observations[i].a_time);
  }
  if (xx < 1e-9) return;
  const double slope = xy / xx;
  double squared = 0;
  for (size_t i = 0; i < _count; ++i) {
    const double predicted = mean_y + slope * (_observations[i].a_time - mean_x);
    const double error = _observations[i].delta - predicted;
    squared += error * error;
  }
  _reference_s = mean_x;
  _offset_s = mean_y;
  _drift_ppm = slope * 1e6;
  _residual_rms_s = std::sqrt(squared / static_cast<double>(_count));
  _fit_valid = std::isfinite(_drift_ppm) && std::isfinite(_residual_rms_s) &&
      std::abs(_drift_ppm) <= _config.maximum_drift_ppm &&
      _residual_rms_s <= _config.maximum_residual_s &&
      max_x - min_x >= _config.minimum_span_s;
}

FusionClockLockStatus FusionLiveClockLock::status(double now_s) noexcept {
  FusionClockLockStatus s{};
  s.uncertainty_s = std::numeric_limits<double>::infinity();
  // A non-finite or backwards caller clock cannot establish freshness. Fail closed rather
  // than reporting a stale lock with a clamped zero age.
  if (!std::isfinite(now_s) || (_last_pair_known && now_s < _last_observation_now)) return s;
  s.observations = _count; s.offset_s = _offset_s; s.drift_ppm = _drift_ppm;
  s.residual_rms_s = _residual_rms_s; s.correlation = _last_correlation;
  if (_last_pair_known && std::isfinite(now_s))
    s.last_observation_age_s = std::max(0.0, now_s - _last_observation_now);
  if (_count > 1) {
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (size_t i=0;i<_count;++i) { lo=std::min(lo,_observations[i].a_time); hi=std::max(hi,_observations[i].a_time); }
    s.span_s = hi-lo;
  }
  const bool enough = _count >= _config.observations_to_lock && _fit_valid;
  if (enough && s.last_observation_age_s <= _config.maximum_holdover_s) {
    s.state = s.last_observation_age_s > 0.05 ? FusionClockLockState::Holdover : FusionClockLockState::Locked;
    s.uncertainty_s = _residual_rms_s + s.last_observation_age_s * 50e-6;
  } else if (_count > 0 && s.last_observation_age_s <= _config.maximum_holdover_s) {
    s.state = FusionClockLockState::Acquiring;
    s.uncertainty_s = _residual_rms_s;
  } else {
    s.state = FusionClockLockState::Unlocked;
    s.uncertainty_s = std::numeric_limits<double>::infinity();
  }
  return s;
}

FusionClockCalibration FusionLiveClockLock::calibration(double now_s) noexcept {
  const auto s = status(now_s);
  if (s.state != FusionClockLockState::Locked && s.state != FusionClockLockState::Holdover)
    return {};
  return {_offset_s, _drift_ppm, _reference_s, s.uncertainty_s, true};
}
} // namespace kp
