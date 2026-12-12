// Deterministic, bounded transition scheduling and robust optical-latency summaries.
// Presentation timestamps are supplied by the display callback; this class never substitutes
// wall-clock time or a timer's requested deadline for an actual presented frame.
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace kp {
struct OpticalSequenceStep {
  uint32_t index = 0;
  bool white = false;
  bool changed = false;  // false: same-state dwell; do not record a display transition yet
  uint16_t hold_ms = 0;  // accumulate dwell intervals until the next changed state is presented
};

class OpticalTransitionSequence {
 public:
  struct Config {
    uint32_t seed = 0x6d2b79f5u;
    uint16_t min_hold_ms = 125;
    uint16_t max_hold_ms = 197;
    uint16_t max_transition_rate_hz = 8;
  };
  OpticalTransitionSequence();
  explicit OpticalTransitionSequence(Config config);
  void reset(uint32_t seed);
  OpticalSequenceStep next();
  bool valid() const { return _valid; }
 private:
  Config _cfg;
  uint32_t _state;
  uint32_t _index = 0;
  bool _white = false;
  bool _valid = false;
  uint32_t random();
};

struct OpticalLatencySummary {
  bool valid = false;
  size_t count = 0;
  double median_ms = 0;
  double mad_ms = 0;       // median absolute deviation, in milliseconds
  double spread95_ms = 0;  // robust normal-equivalent 95% spread: 2.96 * MAD
};

// Fixed-capacity sample set: no allocation and no unbounded growth. Each accepted value
// must already have passed the caller's optical-correlation and timestamp validity checks.
template <size_t Capacity = 64>
class OpticalLatencySamples {
  static_assert(Capacity > 0);
 public:
  bool add(double milliseconds) {
    if (!(milliseconds >= 0.0) || milliseconds > 10000.0 || milliseconds != milliseconds || _count == Capacity)
      return false;
    _samples[_count++] = milliseconds;
    return true;
  }
  void clear() { _count = 0; }
  size_t size() const { return _count; }
  OpticalLatencySummary summary() const {
    OpticalLatencySummary out;
    if (_count == 0) return out;
    auto values = _samples;
    sort(values, _count);
    out.valid = true;
    out.count = _count;
    out.median_ms = median(values, _count);
    std::array<double, Capacity> deviations{};
    for (size_t i = 0; i < _count; ++i) {
      const double d = values[i] - out.median_ms;
      deviations[i] = d < 0 ? -d : d;
    }
    sort(deviations, _count);
    out.mad_ms = median(deviations, _count);
    out.spread95_ms = 2.96 * out.mad_ms;
    return out;
  }
 private:
  std::array<double, Capacity> _samples{};
  size_t _count = 0;
  static void sort(std::array<double, Capacity> &v, size_t n) {
    // Insertion sort is predictable and fast for this deliberately small bounded sample set.
    for (size_t i = 1; i < n; ++i) {
      const double x = v[i];
      size_t j = i;
      while (j && v[j - 1] > x) { v[j] = v[j - 1]; --j; }
      v[j] = x;
    }
  }
  static double median(const std::array<double, Capacity> &v, size_t n) {
    const size_t mid = n / 2;
    return (n & 1u) ? v[mid] : (v[mid - 1] + v[mid]) * 0.5;
  }
};
}  // namespace kp
