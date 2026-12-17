// Small, allocation-free counters used only while an explicit diagnostics capture is active.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

namespace kp {

struct DiagnosticStageTiming {
  static constexpr std::array<uint64_t, 20> kUpperUs{
      1, 2, 4, 8, 16, 32, 64, 128, 256, 512,
      1024, 2048, 4096, 8192, 16384, 32768, 65536, 131072, 262144, 524288};
  std::atomic<uint64_t> count{0}, total_ns{0}, worst_ns{0};
  std::atomic<int> last_cpu_core{-1};
  std::array<std::atomic<uint64_t>, kUpperUs.size()> histogram{};

  void reset() noexcept {
    count.store(0, std::memory_order_relaxed);
    total_ns.store(0, std::memory_order_relaxed);
    worst_ns.store(0, std::memory_order_relaxed);
    last_cpu_core.store(-1, std::memory_order_relaxed);
    for (auto &bucket : histogram) bucket.store(0, std::memory_order_relaxed);
  }
  void record(uint64_t elapsed_ns, int cpu_core) noexcept {
    last_cpu_core.store(cpu_core, std::memory_order_relaxed);
    count.fetch_add(1, std::memory_order_relaxed);
    total_ns.fetch_add(elapsed_ns, std::memory_order_relaxed);
    uint64_t old = worst_ns.load(std::memory_order_relaxed);
    while (old < elapsed_ns &&
           !worst_ns.compare_exchange_weak(old, elapsed_ns, std::memory_order_relaxed)) {}
    const uint64_t elapsed_us = (elapsed_ns + 999) / 1000;
    std::size_t bucket = 0;
    while (bucket + 1 < kUpperUs.size() && elapsed_us > kUpperUs[bucket]) ++bucket;
    histogram[bucket].fetch_add(1, std::memory_order_relaxed);
  }
  std::string json() const {
    const uint64_t n = count.load(std::memory_order_relaxed);
    if (!n) return "{\"count\":0,\"avg_us\":null,\"worst_us\":null,\"p95_us\":null,\"last_cpu_core\":null}";
    const uint64_t target = (n * 95 + 99) / 100;
    uint64_t cumulative = 0, p95 = kUpperUs.back();
    for (std::size_t i = 0; i < histogram.size(); ++i) {
      cumulative += histogram[i].load(std::memory_order_relaxed);
      if (cumulative >= target) { p95 = kUpperUs[i]; break; }
    }
    std::ostringstream out;
    out << "{\"count\":" << n
        << ",\"avg_us\":" << static_cast<double>(total_ns.load(std::memory_order_relaxed)) / n / 1000.0
        << ",\"worst_us\":" << static_cast<double>(worst_ns.load(std::memory_order_relaxed)) / 1000.0
        << ",\"p95_us\":" << p95
        << ",\"last_cpu_core\":" << last_cpu_core.load(std::memory_order_relaxed) << "}";
    return out.str();
  }
};

struct DiagnosticQueueStats {
  std::atomic<uint64_t> samples{0}, depth_sum{0}, high_water{0};
  void reset() noexcept {
    samples.store(0, std::memory_order_relaxed);
    depth_sum.store(0, std::memory_order_relaxed);
    high_water.store(0, std::memory_order_relaxed);
  }
  void observe(size_t depth) noexcept {
    samples.fetch_add(1, std::memory_order_relaxed);
    depth_sum.fetch_add(depth, std::memory_order_relaxed);
    uint64_t old = high_water.load(std::memory_order_relaxed);
    while (old < depth &&
           !high_water.compare_exchange_weak(old, depth, std::memory_order_relaxed)) {}
  }
  std::string json(size_t capacity) const {
    const uint64_t n = samples.load(std::memory_order_relaxed);
    std::ostringstream out;
    out << "{\"capacity\":" << capacity
        << ",\"samples\":" << n
        << ",\"average_depth\":";
    if (n) out << static_cast<double>(depth_sum.load(std::memory_order_relaxed)) / n;
    else out << "null";
    out << ",\"high_water\":" << high_water.load(std::memory_order_relaxed) << "}";
    return out.str();
  }
};


}  // namespace kp
