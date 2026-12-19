// Pure dirty-row bookkeeping shared by the Android screen and host regression tests.
#pragma once
#include <algorithm>
namespace kp {
struct FrameDamage { int lo = 0; int hi = 0; };
inline FrameDamage merge_frame_damage(int current_lo, int current_hi, int height,
                                      int update_y0, int update_y1,
                                      bool restored_full_frame) noexcept {
  if (height <= 0) return {};
  if (restored_full_frame) return {0, height};
  const int lo = std::clamp(update_y0, 0, height);
  const int hi = std::clamp(update_y1, lo, height);
  return {std::min(current_lo, lo), std::max(current_hi, hi)};
}
}  // namespace kp
