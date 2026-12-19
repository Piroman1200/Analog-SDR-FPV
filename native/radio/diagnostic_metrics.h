// Small, allocation-free counters used only while an explicit diagnostics capture is active.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>

namespace kp {

// Called while the diagnostics lifecycle mutex is held. close() stores stopping=true
// before taking that mutex, so a start that acquires it afterwards must be rejected.
inline bool diagnostic_receiver_accepts_start(bool receiver_open, bool stopping) noexcept {
  return receiver_open && !stopping;
}

// Return a conservative allocation budget. UINT64_MAX means a process-scoped
// limit is unavailable/unbounded; in that case system_available is still a useful
// fallback instead of incorrectly treating the budget as zero (common on Android).
inline uint64_t diagnostic_remaining_memory_budget(
    uint64_t virtual_bytes, uint64_t address_limit,
    uint64_t cgroup_limit, uint64_t cgroup_usage,
    uint64_t system_available, bool have_virtual_bytes = true) noexcept {
  uint64_t budget = UINT64_MAX;
  if (address_limit != UINT64_MAX) {
    // A finite address-space cap cannot be converted into a remaining budget
    // without VmSize. Do not mistake missing procfs data for an unlimited cap.
    if (!have_virtual_bytes || address_limit <= virtual_bytes) return 0;
    budget = std::min(budget, address_limit - virtual_bytes);
  }
  if (cgroup_limit != UINT64_MAX) {
    if (cgroup_limit <= cgroup_usage) return 0;
    budget = std::min(budget, cgroup_limit - cgroup_usage);
  }
  // With no finite RLIMIT_AS or cgroup limit, the process is not known to have
  // a tighter cap. Bound the reservation by MemAvailable rather than rejecting
  // every capture merely because Android hides its cgroup accounting.
  return std::min(budget, system_available);
}

struct DiagnosticSampleWindow {
  uint64_t first_index = 0;
  uint64_t end_index = 0;  // exclusive
};

inline bool diagnostic_raw_bank_size_valid(
    size_t byte_count, uint64_t bank_samples, uint64_t bytes_per_sample) noexcept {
  return bank_samples > 0 && bytes_per_sample > 0 &&
      byte_count == bank_samples * bytes_per_sample;
}

// Return the sample-aligned intersection of a bank and the capture's half-open time window.
inline DiagnosticSampleWindow diagnostic_clip_sample_window(
    uint64_t sample_count, int64_t last_sample_ns, double sample_rate_hz,
    int64_t capture_start_ns, int64_t capture_end_ns) noexcept {
  if (sample_count == 0 || !(sample_rate_hz > 0.0) ||
      !std::isfinite(sample_rate_hz) || capture_end_ns <= capture_start_ns) return {};
  const double period_ns = 1e9 / sample_rate_hz;
  const double bank_first_ns = static_cast<double>(last_sample_ns) -
      static_cast<double>(sample_count - 1) * period_ns;
  const double bank_end_ns = static_cast<double>(last_sample_ns) + period_ns;
  const double clipped_start_ns = std::max(bank_first_ns, static_cast<double>(capture_start_ns));
  const double clipped_end_ns = std::min(bank_end_ns, static_cast<double>(capture_end_ns));
  if (clipped_end_ns <= clipped_start_ns) return {};
  const auto to_index = [&](double timestamp_ns) -> uint64_t {
    if (timestamp_ns <= bank_first_ns) return 0;
    if (timestamp_ns >= bank_end_ns) return sample_count;
    const double index = std::ceil((timestamp_ns - bank_first_ns) * sample_rate_hz / 1e9);
    return std::min<uint64_t>(sample_count, static_cast<uint64_t>(std::max(0.0, index)));
  };
  DiagnosticSampleWindow window{to_index(clipped_start_ns), to_index(clipped_end_ns)};
  if (window.end_index < window.first_index) window.end_index = window.first_index;
  return window;
}

// Number of complete samples that may be copied without exceeding a raw-payload byte budget.
// A partial sample is never emitted; callers record the exact remaining-byte condition as incomplete.
inline uint64_t diagnostic_budget_sample_count(
    uint64_t remaining_payload_bytes, uint64_t available_samples,
    uint64_t bytes_per_sample) noexcept {
  if (bytes_per_sample == 0) return 0;
  return std::min<uint64_t>(available_samples, remaining_payload_bytes / bytes_per_sample);
}

struct DiagnosticSequenceGap {
  bool discontinuity = false;
  uint64_t missing = 0;
};

inline DiagnosticSequenceGap diagnostic_sequence_gap(
    uint32_t previous_generation, uint64_t previous_sequence,
    uint32_t next_generation, uint64_t next_sequence) noexcept {
  if (next_generation != previous_generation) return {true, 1};
  if (next_sequence == previous_sequence + 1) return {};
  if (next_sequence > previous_sequence + 1)
    return {true, next_sequence - previous_sequence - 1};
  return {true, 1}; // duplicate or regressed sequence
}

// BankMeta.end_us is quantized by the receiver's 0.2 us hardware timestamp ticks.
// Use a 1 us tolerance to avoid reporting timestamp quantization as a sample discontinuity.
inline bool diagnostic_sample_times_contiguous(
    int64_t previous_last_ns, int64_t previous_period_ns,
    int64_t next_first_ns, int64_t next_period_ns) noexcept {
  if (previous_period_ns <= 0 || next_period_ns <= 0 ||
      previous_last_ns > std::numeric_limits<int64_t>::max() - previous_period_ns)
    return false;
  const int64_t expected = previous_last_ns + previous_period_ns;
  constexpr int64_t tolerance = 1'000;
  const uint64_t delta = next_first_ns >= expected
      ? static_cast<uint64_t>(next_first_ns) - static_cast<uint64_t>(expected)
      : static_cast<uint64_t>(expected) - static_cast<uint64_t>(next_first_ns);
  return delta <= static_cast<uint64_t>(tolerance);
}

// USB completion callbacks are not a sample clock: host scheduling and transfer latency
// vary from bank to bank. Anchor the first bank to its adapter-derived timestamp, then derive
// later bank times from receiver sequence and sample count. Sequence holes remain explicit gaps;
// callback jitter can no longer make an otherwise contiguous IQ stream appear incomplete.
struct ReceiverSampleTimeline {
  bool valid = false;
  uint32_t generation = 0;
  uint64_t sequence = 0;
  uint64_t samples = 0;
  double sample_rate_hz = 0.0;
  int64_t first_sample_ns = 0;

  void reset() noexcept { *this = {}; }

  int64_t normalize_first_sample_ns(
      int64_t observed_first_sample_ns, uint32_t next_generation,
      uint64_t next_sequence, uint64_t next_samples, double next_sample_rate_hz,
      bool &same_generation_contiguous) const noexcept {
    same_generation_contiguous = false;
    if (!valid || next_generation != generation || next_sequence <= sequence ||
        samples == 0 || next_samples == 0 || !(sample_rate_hz > 0.0) ||
        std::abs(next_sample_rate_hz - sample_rate_hz) >
            std::max(1.0, sample_rate_hz * 1e-9)) {
      return observed_first_sample_ns;
    }

    const uint64_t sequence_delta = next_sequence - sequence;
    // A sequence hole has unknown missing-bank lengths. Since bank sizes may vary,
    // extrapolating the previous bank size across the hole would invent sample time.
    // Re-anchor from the adapter estimate and let the existing gap path reacquire.
    if (sequence_delta != 1) return observed_first_sample_ns;
    const long double elapsed_ns =
        static_cast<long double>(samples) * 1'000'000'000.0L /
        static_cast<long double>(sample_rate_hz);
    if (elapsed_ns > static_cast<long double>(INT64_MAX) || elapsed_ns < 0.0L)
      return observed_first_sample_ns;
    const int64_t elapsed_ns_rounded = static_cast<int64_t>(std::llround(elapsed_ns));
    if (first_sample_ns > INT64_MAX - elapsed_ns_rounded) return observed_first_sample_ns;
    same_generation_contiguous = true;
    return first_sample_ns + elapsed_ns_rounded;
  }

  void commit(uint32_t next_generation, uint64_t next_sequence,
              uint64_t next_samples, double next_sample_rate_hz,
              int64_t normalized_first_sample_ns) noexcept {
    valid = true;
    generation = next_generation;
    sequence = next_sequence;
    samples = next_samples;
    sample_rate_hz = next_sample_rate_hz;
    first_sample_ns = normalized_first_sample_ns;
  }
};

// Convert a callback-observed bank end timestamp into the receiver's sample timeline.
// The first bank anchors the stream; contiguous banks advance by the previous bank's
// sample count, independent of host USB callback scheduling jitter. Sequence holes remain
// represented by the sequence delta and are separately reported to the decoder as gaps.
inline int64_t normalize_bank_last_sample_ns(
    ReceiverSampleTimeline &timeline, int64_t observed_last_sample_ns,
    uint32_t generation, uint64_t sequence, uint64_t sample_count,
    double sample_rate_hz, bool &same_generation_contiguous) noexcept {
  same_generation_contiguous = false;
  if (sample_count == 0 || !std::isfinite(sample_rate_hz) || sample_rate_hz <= 0.0) {
    timeline.reset();
    return observed_last_sample_ns;
  }
  const long double sample_span_ns =
      static_cast<long double>(sample_count - 1) * 1'000'000'000.0L /
      static_cast<long double>(sample_rate_hz);
  const long double observed_first =
      static_cast<long double>(observed_last_sample_ns) - sample_span_ns;
  if (!std::isfinite(observed_first) ||
      observed_first < static_cast<long double>(std::numeric_limits<int64_t>::min()) ||
      observed_first > static_cast<long double>(std::numeric_limits<int64_t>::max())) {
    timeline.reset();
    return observed_last_sample_ns;
  }
  const int64_t observed_first_ns = static_cast<int64_t>(std::llround(observed_first));
  const int64_t normalized_first_ns = timeline.normalize_first_sample_ns(
      observed_first_ns, generation, sequence, sample_count, sample_rate_hz,
      same_generation_contiguous);
  const long double normalized_last =
      static_cast<long double>(normalized_first_ns) + sample_span_ns;
  if (!std::isfinite(normalized_last) ||
      normalized_last < static_cast<long double>(std::numeric_limits<int64_t>::min()) ||
      normalized_last > static_cast<long double>(std::numeric_limits<int64_t>::max())) {
    timeline.reset();
    same_generation_contiguous = false;
    return observed_last_sample_ns;
  }
  timeline.commit(generation, sequence, sample_count, sample_rate_hz,
                  normalized_first_ns);
  return static_cast<int64_t>(std::llround(normalized_last));
}

// Append one SDFP v2 record without transforming the packed Bank.data payload.
inline bool diagnostic_append_sdfp_v2_record(
    uint8_t *destination, size_t capacity, size_t &used,
    uint32_t generation, uint64_t sequence, int64_t first_sample_ns,
    double sample_rate_hz, double centre_hz, double shift_hz, float gain_db,
    uint32_t flags, const uint8_t *payload, size_t payload_bytes) noexcept {
  constexpr size_t header_bytes = 64;
  if (!destination || (!payload && payload_bytes != 0) || payload_bytes > UINT32_MAX ||
      used > capacity || payload_bytes > capacity - used ||
      header_bytes > capacity - used - payload_bytes) return false;
  std::array<uint8_t, header_bytes> header{};
  size_t offset = 0;
  auto put = [&](const auto &value) {
    std::memcpy(header.data() + offset, &value, sizeof(value));
    offset += sizeof(value);
  };
  const uint32_t magic = 0x50464453; // "SDFP" on little-endian targets
  const uint16_t version = 2, header_size = header_bytes;
  const uint32_t payload_size = static_cast<uint32_t>(payload_bytes);
  put(magic); put(version); put(header_size); put(payload_size);
  put(generation); put(sequence); put(first_sample_ns);
  put(sample_rate_hz); put(centre_hz); put(shift_hz); put(gain_db); put(flags);
  if (offset > header.size()) return false;
  std::memcpy(destination + used, header.data(), header.size());
  if (payload_bytes) std::memcpy(destination + used + header.size(), payload, payload_bytes);
  used += header.size() + payload_bytes;
  return true;
}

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
  std::atomic<uint64_t> samples{0}, depth_sum{0}, high_water{0}, current_depth{0};
  void reset() noexcept {
    samples.store(0, std::memory_order_relaxed);
    depth_sum.store(0, std::memory_order_relaxed);
    high_water.store(0, std::memory_order_relaxed);
    current_depth.store(0, std::memory_order_relaxed);
    current_depth.store(0, std::memory_order_relaxed);
  }
  void observe(size_t depth) noexcept {
    current_depth.store(depth, std::memory_order_relaxed);
    samples.fetch_add(1, std::memory_order_relaxed);
    depth_sum.fetch_add(depth, std::memory_order_relaxed);
    current_depth.store(depth, std::memory_order_relaxed);
    uint64_t old = high_water.load(std::memory_order_relaxed);
    while (old < depth &&
           !high_water.compare_exchange_weak(old, depth, std::memory_order_relaxed)) {}
  }
  std::string json(size_t capacity) const {
    const uint64_t n = samples.load(std::memory_order_relaxed);
    std::ostringstream out;
    out << "{\"capacity\":" << capacity
        << ",\"samples\":" << n
        << ",\"current_depth\":" << current_depth.load(std::memory_order_relaxed)
        << ",\"average_depth\":";
    if (n) out << static_cast<double>(depth_sum.load(std::memory_order_relaxed)) / n;
    else out << "null";
    out << ",\"high_water\":" << high_water.load(std::memory_order_relaxed) << "}";
    return out.str();
  }
};


}  // namespace kp
