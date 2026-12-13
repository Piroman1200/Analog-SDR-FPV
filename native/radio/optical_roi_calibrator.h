// Automatic ROI selection/alignment for the optical loopback diagnostic.
// Original implementation for SDR FPV; no upstream code reused. Fixed storage after construction.
//
// While the on-screen target toggles black/white, every (picture row x luma bin) cell is classified per
// decoded line. A cell that repeatedly shows BOTH extremes and rarely shows mid-grey follows the target; cells
// that stay static, mid-grey or noisy do not. The largest all-active rectangle is the ROI. A second stage
// (OpticalRoiCoverage) then measures how many ROI rows a decoder field really delivers, so the observer's
// `min_rows` is measured on real decoder output instead of assumed from an interlace layout.
#pragma once
#include <bitset>
#include <cstdint>
#include <vector>

#include "optical_line_capture.h"
#include "optical_roi_observer.h"

namespace kp {

struct OpticalRoi {
  bool valid = false;
  int row_begin = 0, row_end = 0;  // picture rows [begin, end)
  int bin_begin = 0, bin_end = 0;  // luma bins    [begin, end)
  int rows() const { return row_end - row_begin; }
  int bins() const { return bin_end - bin_begin; }
};

class OpticalRoiCalibrator {
 public:
  static constexpr int kRows = OpticalRoiObserver::kMaxRow;
  static constexpr int kBins = static_cast<int>(OpticalLineSample::kLumaBins);
  struct Config {
    uint8_t black_max = 80, white_min = 176;
    uint8_t flags_required = 2 | 4 | 16 | 32 | 64;  // identity, sync lock, samples, both timestamps (no holdover)
    uint16_t min_state_samples = 6;                  // per cell and per extreme
    uint8_t max_mid_percent = 20;                    // cells that are mid-grey more often than this are not the target
    int min_rows = 16, min_bins = 4;                 // smallest acceptable ROI
    int margin_rows = 2, margin_bins = 1;            // shrink away from the target's edges when the ROI is large enough
  };
  OpticalRoiCalibrator() : OpticalRoiCalibrator(Config{}) {}
  explicit OpticalRoiCalibrator(Config config);
  void reset();
  void push(const OpticalLineSample &line);  // lines outside the valid flags / row range are ignored
  uint64_t lines_used() const { return _used; }
  OpticalRoi select() const;  // const; O(rows x bins); call once calibration data has accumulated

 private:
  struct Cell { uint16_t black = 0, white = 0, mid = 0; };
  Config _cfg;
  std::vector<Cell> _cells;  // kRows x kBins, allocated once
  uint64_t _used = 0;
  bool active(const Cell &c) const;
};

// Measures distinct valid ROI rows per decoder field. Fields are delimited by stream/decoder/field sequence.
class OpticalRoiCoverage {
 public:
  static constexpr int kMaxFields = 128;
  static constexpr size_t kRowsBits = OpticalRoiObserver::kMaxRow;
  OpticalRoiCoverage() = default;
  void begin(const OpticalRoi &roi, uint8_t flags_required = 2 | 4 | 16 | 32 | 64);
  void push(const OpticalLineSample &line);
  int fields() const { return _count; }
  // Conservative per-field row requirement: the 20th percentile of completed fields' distinct ROI rows
  // (so ~80% of ordinary fields are "covered"). 0 until at least one field completed.
  int min_rows() const;
  int median_rows() const;

 private:
  OpticalRoi _roi;
  uint8_t _flags = 0;
  bool _have = false;
  uint64_t _stream = 0, _decoder = 0, _field = 0;
  std::bitset<kRowsBits> _seen;
  int _rows = 0;
  int _counts[kMaxFields] = {};
  int _count = 0;
  void finish();
  static int percentile(const int *counts, int n, int pct);
};

}  // namespace kp
