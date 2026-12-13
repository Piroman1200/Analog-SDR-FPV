#include "optical_roi_calibrator.h"

#include <algorithm>

namespace kp {

OpticalRoiCalibrator::OpticalRoiCalibrator(Config config)
    : _cfg(config), _cells(static_cast<size_t>(kRows) * kBins) {}

void OpticalRoiCalibrator::reset() {
  std::fill(_cells.begin(), _cells.end(), Cell{});
  _used = 0;
}

void OpticalRoiCalibrator::push(const OpticalLineSample &line) {
  if ((line.flags & _cfg.flags_required) != _cfg.flags_required || (line.flags & 8u)) return;
  if (line.picture_row < 0 || line.picture_row >= kRows) return;
  Cell *row = &_cells[static_cast<size_t>(line.picture_row) * kBins];
  for (int b = 0; b < kBins; ++b) {
    const uint8_t v = line.luma[static_cast<size_t>(b)];
    uint16_t &slot = v >= _cfg.white_min ? row[b].white : v <= _cfg.black_max ? row[b].black : row[b].mid;
    if (slot != UINT16_MAX) ++slot;
  }
  ++_used;
}

bool OpticalRoiCalibrator::active(const Cell &c) const {
  if (c.black < _cfg.min_state_samples || c.white < _cfg.min_state_samples) return false;
  const uint32_t total = static_cast<uint32_t>(c.black) + c.white + c.mid;
  return static_cast<uint32_t>(c.mid) * 100u <= total * _cfg.max_mid_percent;
}

OpticalRoi OpticalRoiCalibrator::select() const {
  OpticalRoi best;
  long best_area = 0;
  int heights[kBins] = {};
  for (int r = 0; r < kRows; ++r) {
    for (int b = 0; b < kBins; ++b)
      heights[b] = active(_cells[static_cast<size_t>(r) * kBins + b]) ? heights[b] + 1 : 0;
    // Largest rectangle in the histogram of consecutive active rows ending at row r.
    int stack[kBins + 1];
    int top = 0;
    for (int b = 0; b <= kBins; ++b) {
      const int h = b < kBins ? heights[b] : 0;
      int start = b;
      while (top > 0 && heights[stack[top - 1]] >= h) {
        const int idx = stack[--top];
        const int hh = heights[idx];
        const int left = top > 0 ? stack[top - 1] + 1 : 0;
        const int width = b - left;
        const long area = static_cast<long>(hh) * width;
        if (hh > 0 && area > best_area) {
          best_area = area;
          best.row_begin = r - hh + 1;
          best.row_end = r + 1;
          best.bin_begin = left;
          best.bin_end = b;
        }
        start = left;
      }
      (void)start;
      if (b < kBins) stack[top++] = b;
    }
  }
  if (best_area == 0 || best.rows() < _cfg.min_rows || best.bins() < _cfg.min_bins) return OpticalRoi{};
  // Stay clear of the target's edges (blur, lens vignetting) while the ROI stays above the minimum size.
  if (best.rows() - 2 * _cfg.margin_rows >= _cfg.min_rows) { best.row_begin += _cfg.margin_rows; best.row_end -= _cfg.margin_rows; }
  if (best.bins() - 2 * _cfg.margin_bins >= _cfg.min_bins) { best.bin_begin += _cfg.margin_bins; best.bin_end -= _cfg.margin_bins; }
  best.valid = true;
  return best;
}

void OpticalRoiCoverage::begin(const OpticalRoi &roi, uint8_t flags_required) {
  _roi = roi;
  _flags = flags_required;
  _have = false;
  _seen.reset();
  _rows = 0;
  _count = 0;
}

void OpticalRoiCoverage::finish() {
  if (_have && _rows > 0 && _count < kMaxFields) _counts[_count++] = _rows;
  _seen.reset();
  _rows = 0;
}

void OpticalRoiCoverage::push(const OpticalLineSample &line) {
  if (!_roi.valid || _count >= kMaxFields) return;
  if (_have && (line.input_stream_generation != _stream || line.decoder_instance_generation != _decoder ||
                line.field_sequence != _field)) {
    finish();
    _have = false;
  }
  if (!_have) {
    _have = true;
    _stream = line.input_stream_generation;
    _decoder = line.decoder_instance_generation;
    _field = line.field_sequence;
  }
  if ((line.flags & _flags) != _flags || (line.flags & 8u)) return;
  if (line.picture_row < _roi.row_begin || line.picture_row >= _roi.row_end) return;
  const size_t row = static_cast<size_t>(line.picture_row);
  if (_seen.test(row)) return;
  _seen.set(row);
  ++_rows;
}

int OpticalRoiCoverage::percentile(const int *counts, int n, int pct) {
  if (n <= 0) return 0;
  int sorted[kMaxFields];
  std::copy(counts, counts + n, sorted);
  std::sort(sorted, sorted + n);
  return sorted[std::min(n - 1, n * pct / 100)];
}

int OpticalRoiCoverage::min_rows() const { return percentile(_counts, _count, 20); }
int OpticalRoiCoverage::median_rows() const { return percentile(_counts, _count, 50); }

}  // namespace kp
