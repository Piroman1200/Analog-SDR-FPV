#include "fusion.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>

namespace kp::fusion {

RegionSelector::RegionSelector(SelectorOptions options) : _options(options) {
  if (_options.region_pixels <= 0) _options.region_pixels = 4;
  if (!std::isfinite(_options.switch_margin) || _options.switch_margin < 0)
    _options.switch_margin = 0.05f;
  if (_options.switch_dwell_lines == 0) _options.switch_dwell_lines = 1;
  if (!std::isfinite(_options.score_smoothing) || _options.score_smoothing <= 0.0f ||
      _options.score_smoothing > 1.0f)
    _options.score_smoothing = 0.5f;
}

void RegionSelector::prepare(std::size_t width) {
  if (width == 0) { reset(); return; }
  const std::size_t count = 1 + (width - 1) / static_cast<std::size_t>(_options.region_pixels);
  if (_width != width || _regions.size() != count) {
    _width = width;
    _regions.assign(count, RegionState{});
  }
}

void RegionSelector::reset() {
  _width = 0;
  _regions.clear();
}

bool RegionSelector::fuse(const SourceLine &a, const SourceLine &b, std::span<uint32_t> output) {
  const std::size_t width = output.size();
  if (width == 0 || a.pixels.size() < width || b.pixels.size() < width) return false;
  const std::size_t region_pixels = static_cast<std::size_t>(_options.region_pixels);
  const std::size_t count = 1 + (width - 1) / region_pixels;
  if (a.quality.size() != count || b.quality.size() != count ||
      a.eligible.size() != count || b.eligible.size() != count)
    return false;

  // Snapshot any source that overlaps the destination before writing the first region.
  // Per-region memcpy/memmove alone is insufficient: an early output region can overwrite
  // source pixels needed by a later region when the spans partially overlap.
  std::vector<uint32_t> a_copy, b_copy;
  std::span<const uint32_t> pixels_a = a.pixels.first(width);
  std::span<const uint32_t> pixels_b = b.pixels.first(width);
  const std::less<const uint32_t *> less;
  const auto overlaps_output = [&](std::span<const uint32_t> source) {
    return less(output.data(), source.data() + width) &&
           less(source.data(), output.data() + width);
  };
  if (overlaps_output(pixels_a)) {
    a_copy.assign(pixels_a.begin(), pixels_a.end());
    pixels_a = a_copy;
  }
  if (overlaps_output(pixels_b)) {
    b_copy.assign(pixels_b.begin(), pixels_b.end());
    pixels_b = b_copy;
  }

  if (_width != width || _regions.size() != count) {
    _width = width;
    _regions.assign(count, RegionState{});
  }

  for (std::size_t r = 0; r < count; ++r) {
    RegionState &state = _regions[r];
    // Eligibility is a hard gate. Never let a smoothed score keep a stale source alive.
    const bool valid_a = a.eligible[r] != 0 && std::isfinite(a.quality[r]) &&
                         a.quality[r] >= 0.0f && a.quality[r] <= 1.0f;
    const bool valid_b = b.eligible[r] != 0 && std::isfinite(b.quality[r]) &&
                         b.quality[r] >= 0.0f && b.quality[r] <= 1.0f;

    if (valid_a) {
      state.smoothed_a = state.has_a
          ? state.smoothed_a + _options.score_smoothing * (a.quality[r] - state.smoothed_a)
          : a.quality[r];
      state.has_a = true;
    } else {
      state.has_a = false;
    }
    if (valid_b) {
      state.smoothed_b = state.has_b
          ? state.smoothed_b + _options.score_smoothing * (b.quality[r] - state.smoothed_b)
          : b.quality[r];
      state.has_b = true;
    } else {
      state.has_b = false;
    }

    int best = -1;
    if (valid_a && valid_b) best = state.smoothed_a >= state.smoothed_b ? 0 : 1;
    else if (valid_a) best = 0;
    else if (valid_b) best = 1;

    if (best < 0) {
      state = RegionState{};
    } else if (state.selected < 0 || (state.selected == 0 && !valid_a) ||
               (state.selected == 1 && !valid_b)) {
      // Initial selection and hard source loss bypass score smoothing and dwell.
      state.selected = best;
      state.challenger = -1;
      state.challenger_lines = 0;
    } else if (best == state.selected) {
      state.challenger = -1;
      state.challenger_lines = 0;
    } else {
      const float incumbent = state.selected == 0 ? state.smoothed_a : state.smoothed_b;
      const float candidate = best == 0 ? state.smoothed_a : state.smoothed_b;
      if (candidate > incumbent + _options.switch_margin) {
        if (state.challenger == best) ++state.challenger_lines;
        else {
          state.challenger = best;
          state.challenger_lines = 1;
        }
        if (state.challenger_lines >= _options.switch_dwell_lines) {
          state.selected = best;
          state.challenger = -1;
          state.challenger_lines = 0;
        }
      } else {
        state.challenger = -1;
        state.challenger_lines = 0;
      }
    }

    const std::size_t x0 = r * region_pixels;
    const std::size_t n = std::min(region_pixels, width - x0);
    if (state.selected == 0)
      std::memcpy(output.data() + x0, pixels_a.data() + x0, n * sizeof(uint32_t));
    else if (state.selected == 1)
      std::memcpy(output.data() + x0, pixels_b.data() + x0, n * sizeof(uint32_t));
    else
      std::fill(output.begin() + static_cast<std::ptrdiff_t>(x0),
                output.begin() + static_cast<std::ptrdiff_t>(x0 + n), 0xff000000u);
  }
  return true;
}

}  // namespace kp::fusion
