#include "fusion_line_pairer.h"
#include <cmath>
namespace kp {
double FusionClockCalibration::to_common(double source_s) const noexcept {
  if (!valid || !std::isfinite(source_s) || !std::isfinite(offset_s) ||
      !std::isfinite(drift_ppm) || !std::isfinite(reference_s)) return NAN;
  return source_s + offset_s + (source_s - reference_s) * drift_ppm * 1e-6;
}
}  // namespace kp
