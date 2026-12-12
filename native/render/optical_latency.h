// Optical loopback measurement primitives. Original implementation for SDR FPV; no upstream code reused.
#pragma once
#include <cstdint>
#include <vector>
namespace kp {
struct OpticalTargetTransition { bool white = false; double presented_s = 0; uint64_t generation = 0; };
// Pixel positions are inspected, but timing is line-quantized: Frame exposes first/last line timestamps only.
struct OpticalLatencyResult {
  bool valid = false, first_pixel_valid = false, full_frame_valid = false, timed_out = false;
  double first_pixel_ms = 0, full_frame_ms = 0;
  int rows_required = 0, rows_confirmed = 0, first_row = -1, last_row = -1;
  bool line_quantized = true;
};
// Fixed decoded-frame ROI; excludes UI inset/borders. begin() snapshots the pre-transition
// target-state mask once; observe() compares against it and performs no heap allocation.
class OpticalLatencyTracker {
 public:
  struct Config { int x0 = 0, x1 = 0, y0 = 0, y1 = 0, min_run = 8, threshold = 128; double max_latency_s = 1.0; };
  explicit OpticalLatencyTracker(Config config);
  // baseline_s must be a monotonic timestamp before presented_s, from the same clock domain.
  // The baseline frame is copied into preallocated storage; later observations count only
  // pixels that were not already in the target state and have now changed into it.
  bool begin(const OpticalTargetTransition &transition, const uint8_t *baseline_rgbx,
             int width, int height, double baseline_s);
  // timed_out becomes true once an entire observation strip starts beyond the configured
  // latency window. An expired run is terminal and cannot be revived by stale/out-of-order frames.
  OpticalLatencyResult observe(const uint8_t *rgbx, int width, int height, int y0, int y1,
                               double t_first_s, double t_last_s, uint64_t generation);
  void reset();
 private:
  Config _cfg;
  OpticalTargetTransition _transition{};
  std::vector<uint8_t> _rows;
  std::vector<uint8_t> _baseline_target;
  OpticalLatencyResult _result{};
  double _latest_confirmed_line_s = 0;
  int _frame_width = 0, _frame_height = 0;
  bool _active = false;
  bool row_has_changed_run(const uint8_t *row, int y) const;
  bool row_is_complete(const uint8_t *row, int y) const;
};
}  // namespace kp
