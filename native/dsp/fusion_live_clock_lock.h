// FUS-009: bounded live inter-decoder clock alignment from corresponding decoded rows.
#pragma once
#include "fusion_line_pairer.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace kp {
enum class FusionClockLockState { Unlocked, Acquiring, Locked, Holdover };

struct FusionClockLockConfig {
  size_t observations_to_lock = 8;
  double minimum_span_s = 0.15;
  double minimum_observation_interval_s = 0.01;
  double maximum_residual_s = 0.00035;
  double maximum_drift_ppm = 1000.0;
  double maximum_holdover_s = 0.35;
  double minimum_correlation = 0.72;
  double minimum_peak_margin = 0.025;
  int maximum_horizontal_shift = 8;
};

struct FusionClockLockStatus {
  FusionClockLockState state = FusionClockLockState::Unlocked;
  size_t observations = 0;
  double span_s = 0;
  double offset_s = 0;
  double drift_ppm = 0;
  double residual_rms_s = 0;
  double uncertainty_s = 0;
  double last_observation_age_s = 0;
  double correlation = 0;
};

class FusionLiveClockLock {
 public:
  explicit FusionLiveClockLock(FusionClockLockConfig config = {}) noexcept : _config(config) {}
  // Called by the single fusion consumer with the two current queue heads.
  // Returns true only when this pair contributed a new, unambiguous observation.
  bool observe(const FusionLineRecord &a, const FusionLineRecord &b, double now_s) noexcept;
  FusionClockCalibration calibration(double now_s) noexcept;
  FusionClockLockStatus status(double now_s) noexcept;
  void reset() noexcept;
 private:
  struct Observation { double a_time = 0, delta = 0, correlation = 0; };
  bool correlate(const FusionLineRecord &a, const FusionLineRecord &b,
                 double &score, double &margin) const noexcept;
  void fit() noexcept;
  FusionClockLockConfig _config;
  std::array<Observation, 32> _observations{};
  size_t _count = 0, _next = 0;
  uint64_t _a_input_generation = 0, _a_decoder_generation = 0;
  uint64_t _b_input_generation = 0, _b_decoder_generation = 0;
  bool _generation_known = false, _last_pair_known = false, _fit_valid = false;
  double _last_a_time = 0, _last_b_time = 0, _last_observation_now = 0;
  double _reference_s = 0, _offset_s = 0, _drift_ppm = 0, _residual_rms_s = 0;
  double _last_correlation = 0;
};
} // namespace kp
