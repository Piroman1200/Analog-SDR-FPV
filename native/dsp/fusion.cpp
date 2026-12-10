#include "fusion.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace kp::fusion {

RegionSelector::RegionSelector(SelectorOptions options) : _options(options) {
  if (_options.region_pixels <= 0) _options.region_pixels = 4;
  if (!std::isfinite(_options.switch_margin) || _options.switch_margin < 0)
    _options.switch_margin = 0.05f;
  if (_options.switch_dwell_lines == 0) _options.switch_dwell_lines = 1;
}

void RegionSelector::reset() {
  _width = 0;
  _regions.clear();
}

bool RegionSelector::fuse(const SourceLine &a, const SourceLine &b, uint32_t *output, int width) {
  if (!output || !a.pixels || !b.pixels || width <= 0) return false;
  const size_t count = static_cast<size_t>((width + _options.region_pixels - 1) / _options.region_pixels);
  if (a.quality.size() != count || b.quality.size() != count ||
      a.eligible.size() != count || b.eligible.size() != count)
    return false;

  if (_width != width || _regions.size() != count) {
    _width = width;
    _regions.assign(count, RegionState{});
  }

  for (size_t r = 0; r < count; ++r) {
    // Reject out-of-contract scores as well as NaN/Inf; eligibility is a hard gate, not a score penalty.
    const bool valid_a = a.eligible[r] != 0 && std::isfinite(a.quality[r]) &&
                         a.quality[r] >= 0.0f && a.quality[r] <= 1.0f;
    const bool valid_b = b.eligible[r] != 0 && std::isfinite(b.quality[r]) &&
                         b.quality[r] >= 0.0f && b.quality[r] <= 1.0f;
    RegionState &state = _regions[r];

    int best = -1;
    if (valid_a && valid_b) best = a.quality[r] >= b.quality[r] ? 0 : 1;
    else if (valid_a) best = 0;
    else if (valid_b) best = 1;

    if (best < 0) {
      state = RegionState{};
    } else if (state.selected < 0 || (state.selected == 0 && !valid_a) ||
               (state.selected == 1 && !valid_b)) {
      state = RegionState{best, -1, 0};
    } else if (best == state.selected) {
      state.challenger = -1;
      state.challenger_lines = 0;
    } else {
      const float incumbent = state.selected == 0 ? a.quality[r] : b.quality[r];
      const float candidate = best == 0 ? a.quality[r] : b.quality[r];
      if (candidate > incumbent + _options.switch_margin) {
        if (state.challenger == best) ++state.challenger_lines;
        else {
          state.challenger = best;
          state.challenger_lines = 1;
        }
        if (state.challenger_lines >= _options.switch_dwell_lines)
          state = RegionState{best, -1, 0};
      } else {
        state.challenger = -1;
        state.challenger_lines = 0;
      }
    }

    const int x0 = static_cast<int>(r) * _options.region_pixels;
    const int n = std::min(_options.region_pixels, width - x0);
    if (state.selected == 0) std::memcpy(output + x0, a.pixels + x0, static_cast<size_t>(n) * sizeof(uint32_t));
    else if (state.selected == 1) std::memcpy(output + x0, b.pixels + x0, static_cast<size_t>(n) * sizeof(uint32_t));
    else std::fill(output + x0, output + x0 + n, 0xff000000u);
  }
  return true;
}

}  // namespace kp::fusion
