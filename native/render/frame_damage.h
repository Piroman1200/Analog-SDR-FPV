// Pure frame-buffer copy and dirty-row bookkeeping shared by Android and host tests.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace kp {
struct FrameDamage {
  int lo = 0;
  int hi = 0;
};

struct FrameUpdate {
  FrameDamage damage;
  int copied_lo = 0;
  int copied_hi = 0;
};

// Copy the changed rows from the decoder's full backing raster. After take_picture() swaps
// buffers, pending_behind is true and the backing raster must be restored in full, not just
// the callback's strip. The returned damage range must describe exactly what was copied.
inline FrameUpdate update_frame_buffer(uint8_t *destination, const uint8_t *source,
                                       size_t row_bytes, int height,
                                       int current_lo, int current_hi,
                                       int update_y0, int update_y1,
                                       bool restore_full_frame) noexcept {
  if (!destination || !source || row_bytes == 0 || height <= 0) return {};
  const int copy_lo = restore_full_frame ? 0 : std::clamp(update_y0, 0, height);
  const int copy_hi = restore_full_frame ? height : std::clamp(update_y1, copy_lo, height);
  if (copy_hi > copy_lo) {
    std::memcpy(destination + static_cast<size_t>(copy_lo) * row_bytes,
                source + static_cast<size_t>(copy_lo) * row_bytes,
                static_cast<size_t>(copy_hi - copy_lo) * row_bytes);
  }
  if (restore_full_frame) return {{0, height}, copy_lo, copy_hi};
  return {{std::min(current_lo, copy_lo), std::max(current_hi, copy_hi)}, copy_lo, copy_hi};
}
}  // namespace kp
