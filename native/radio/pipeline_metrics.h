// fpvDROID radio: fixed-memory, lock-free host-side pipeline stage timing.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace kp {

// Cumulative timing with a fixed logarithmic histogram. Percentiles are approximate
// bucket upper bounds; updates never allocate or acquire a mutex.
class StageMetric {
 public:
  static constexpr size_t kBuckets = 64;

  void add(uint64_t ns) noexcept {
    _count.fetch_add(1, std::memory_order_relaxed);
    _total_ns.fetch_add(ns, std::memory_order_relaxed);
    size_t bucket = 0;
    for (uint64_t value = ns; value > 1 && bucket + 1 < kBuckets; value >>= 1) ++bucket;
    _histogram[bucket].fetch_add(1, std::memory_order_relaxed);
    uint64_t old = _maximum_ns.load(std::memory_order_relaxed);
    while (old < ns && !_maximum_ns.compare_exchange_weak(old, ns, std::memory_order_relaxed)) {}
  }

  void reset() noexcept {
    _count.store(0, std::memory_order_relaxed);
    _total_ns.store(0, std::memory_order_relaxed);
    _maximum_ns.store(0, std::memory_order_relaxed);
    for (auto &bucket : _histogram) bucket.store(0, std::memory_order_relaxed);
  }

  uint64_t count() const noexcept { return _count.load(std::memory_order_relaxed); }
  uint64_t average_ns() const noexcept {
    const uint64_t n = count();
    return n ? _total_ns.load(std::memory_order_relaxed) / n : 0;
  }
  uint64_t maximum_ns() const noexcept { return _maximum_ns.load(std::memory_order_relaxed); }

  uint64_t percentile_ns(uint64_t percentile) const noexcept {
    const uint64_t n = count();
    if (!n) return 0;
    const uint64_t target = (n / 100) * percentile + ((n % 100) * percentile + 99) / 100;
    uint64_t seen = 0;
    for (size_t i = 0; i < kBuckets; ++i) {
      seen += _histogram[i].load(std::memory_order_relaxed);
      if (seen >= target)
        return i >= 63 ? std::numeric_limits<uint64_t>::max() : (uint64_t{1} << (i + 1));
    }
    return maximum_ns();
  }

 private:
  std::atomic<uint64_t> _count{0}, _total_ns{0}, _maximum_ns{0};
  std::array<std::atomic<uint64_t>, kBuckets> _histogram{};
};

// Named measurements for the complete receiver-to-decoder processing path.
struct PipelineMetrics {
  StageMetric usb_callback_copy;
  StageMetric dsp_queue_wait;
  StageMetric dsp_bank_processing;
  StageMetric decode_queue_wait;
  StageMetric decoder_block_processing;

  void reset() noexcept {
    usb_callback_copy.reset();
    dsp_queue_wait.reset();
    dsp_bank_processing.reset();
    decode_queue_wait.reset();
    decoder_block_processing.reset();
  }
};

}  // namespace kp
