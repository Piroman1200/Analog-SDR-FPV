#include "optical_latency.h"
#include <algorithm>
#include <cmath>
#include <limits>
namespace kp {
namespace { bool finite_positive(double v) { return std::isfinite(v) && v > 0; } }
OpticalLatencyTracker::OpticalLatencyTracker(Config config) : _cfg(config) {
  if (_cfg.x0 < 0 || _cfg.x1 <= _cfg.x0 || _cfg.y0 < 0 || _cfg.y1 <= _cfg.y0 ||
      _cfg.min_run < 1 || _cfg.threshold < 1 || _cfg.threshold > 254 || !finite_positive(_cfg.max_latency_s))
    _cfg = {};
  if (_cfg.x1 > _cfg.x0 && _cfg.y1 > _cfg.y0) {
    const size_t roi_width = static_cast<size_t>(_cfg.x1 - _cfg.x0);
    const size_t roi_height = static_cast<size_t>(_cfg.y1 - _cfg.y0);
    if (static_cast<size_t>(_cfg.min_run) > roi_width ||
        roi_width > std::numeric_limits<size_t>::max() / roi_height) {
      // An impossible contiguous-run threshold can never produce a result; reject the ROI
      // rather than leaving a tracker that appears active but can never complete.
      _cfg = {};
      return;
    }
    _rows.resize(roi_height, 0);
    _baseline_target.resize(roi_width * roi_height, 0);
  }
}
bool OpticalLatencyTracker::begin(const OpticalTargetTransition &transition,
                                  const uint8_t *baseline_rgbx, int width, int height,
                                  double baseline_s) {
  reset();
  if (!finite_positive(transition.presented_s) || !finite_positive(baseline_s) ||
      baseline_s >= transition.presented_s || !baseline_rgbx || _rows.empty() ||
      width < _cfg.x1 || height < _cfg.y1)
    return false;

  _transition = transition;
  _frame_width = width;
  _frame_height = height;
  const size_t roi_width = static_cast<size_t>(_cfg.x1 - _cfg.x0);
  for (int y = _cfg.y0; y < _cfg.y1; ++y) {
    const uint8_t *row = baseline_rgbx + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
    for (int x = _cfg.x0; x < _cfg.x1; ++x) {
      const uint8_t *p = row + static_cast<size_t>(x) * 4;
      const int luma = (77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8;
      const bool already_target = _transition.white ? luma >= _cfg.threshold : luma < _cfg.threshold;
      const size_t index = static_cast<size_t>(y - _cfg.y0) * roi_width +
                           static_cast<size_t>(x - _cfg.x0);
      _baseline_target[index] = already_target ? 1u : 0u;
    }
  }
  _result.rows_required = static_cast<int>(_rows.size());
  _active = true;
  return true;
}
bool OpticalLatencyTracker::row_has_changed_run(const uint8_t *row, int y) const {
  const size_t roi_width = static_cast<size_t>(_cfg.x1 - _cfg.x0);
  const size_t baseline_offset = static_cast<size_t>(y - _cfg.y0) * roi_width;
  int run = 0;
  for (int x = _cfg.x0; x < _cfg.x1; ++x) {
    const uint8_t *p = row + static_cast<size_t>(x) * 4;
    const int luma = (77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8;
    const bool target = _transition.white ? luma >= _cfg.threshold : luma < _cfg.threshold;
    const bool changed_to_target = !_baseline_target[baseline_offset + static_cast<size_t>(x - _cfg.x0)] && target;
    run = changed_to_target ? run + 1 : 0;
    if (run >= _cfg.min_run) return true;
  }
  return false;
}
bool OpticalLatencyTracker::row_is_complete(const uint8_t *row, int y) const {
  const size_t roi_width = static_cast<size_t>(_cfg.x1 - _cfg.x0);
  const size_t baseline_offset = static_cast<size_t>(y - _cfg.y0) * roi_width;
  size_t required = 0;
  for (int x = _cfg.x0; x < _cfg.x1; ++x) {
    const size_t index = baseline_offset + static_cast<size_t>(x - _cfg.x0);
    if (_baseline_target[index]) continue;
    ++required;
    const uint8_t *p = row + static_cast<size_t>(x) * 4;
    const int luma = (77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8;
    const bool target = _transition.white ? luma >= _cfg.threshold : luma < _cfg.threshold;
    if (!target) return false;
  }
  return required != 0;
}
OpticalLatencyResult OpticalLatencyTracker::observe(const uint8_t *rgbx, int width, int height, int y0, int y1,
                                                     double t_first_s, double t_last_s, uint64_t generation) {
  if (!_active || !rgbx || width != _frame_width || height != _frame_height ||
      width < _cfg.x1 || height < _cfg.y1 || y0 < 0 || y1 <= y0 || y1 > height ||
      !finite_positive(t_first_s) || !finite_positive(t_last_s) || t_last_s < t_first_s ||
      generation != _transition.generation) {
    if (_active && generation != _transition.generation) reset();
    return _result;
  }
  // Once even the first line in an incoming strip is beyond the latency budget, every
  // later line is necessarily too late. Make timeout terminal so a stale/out-of-order
  // frame cannot subsequently turn an expired measurement into a plausible result.
  if (t_first_s > _transition.presented_s + _cfg.max_latency_s) {
    _result.timed_out = true;
    _active = false;
    return _result;
  }
  const int span = y1 - y0;
  for (int y = std::max(y0, _cfg.y0); y < std::min(y1, _cfg.y1); ++y) {
    const size_t row_index = static_cast<size_t>(y - _cfg.y0);
    if (_rows[row_index]) continue;
    const uint8_t *row = rgbx + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
    const bool first_change_seen = row_has_changed_run(row, y);
    // A row with only one or two changed pixels can satisfy the all-pixels predicate when
    // most of the ROI was already at target. Require the same contiguous evidence threshold
    // used for first-change detection before accepting that row as completed.
    const bool row_complete = first_change_seen && row_is_complete(row, y);
    if (!first_change_seen && !row_complete) continue;
    const double fraction = span > 1 ? static_cast<double>(y - y0) / static_cast<double>(span - 1) : 0.0;
    const double line_time = t_first_s + (t_last_s - t_first_s) * fraction;
    const double age = line_time - _transition.presented_s;
    if (age < 0 || age > _cfg.max_latency_s) continue;
    if (first_change_seen && (!_result.first_pixel_valid ||
        line_time < _transition.presented_s + _result.first_pixel_ms / 1000.0)) {
      _result.first_pixel_valid = true;
      _result.first_pixel_ms = age * 1000.0;
      _result.first_row = y;
    }
    if (!row_complete) continue;
    _rows[row_index] = 1;
    ++_result.rows_confirmed;
    if (line_time >= _latest_confirmed_line_s) {
      _latest_confirmed_line_s = line_time;
      _result.last_row = y;
    }
    if (_result.rows_confirmed == _result.rows_required) {
      _result.full_frame_valid = true;
      _result.full_frame_ms = (_latest_confirmed_line_s - _transition.presented_s) * 1000.0;
      _result.valid = _result.first_pixel_valid;
      _active = false;
    }
  }
  return _result;
}
void OpticalLatencyTracker::reset() {
  std::fill(_rows.begin(), _rows.end(), 0);
  _transition = {};
  _result = {};
  _latest_confirmed_line_s = 0;
  _frame_width = _frame_height = 0;
  _active = false;
}
}  // namespace kp
