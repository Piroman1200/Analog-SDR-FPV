#include "radio.h"
#include "fusion_work_batch.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <cstdio>
#include <new>
#if defined(__linux__)
#include <sys/resource.h>
#endif
#if defined(__linux__)
#include <sched.h>
#include <unistd.h>
#endif

#include "log.h"
#include "receiver.h"
#include "retune.h"
#include "spectrum.h"
#include "stream88xx.h"
#include "thread_placement.h"

namespace kp {

namespace {
// Keep each worker activation bounded, but drain twice the former batch before yielding.
// If more rows remain, fusion_loop immediately schedules another activation.
constexpr int kFusionWorkerDrainBudget = 64;
int diagnostic_cpu_core() noexcept {
#if defined(__linux__)
  return sched_getcpu();
#else
  return -1;
#endif
}
int64_t diagnostic_now_ns() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}
}  // namespace

int64_t now_ms() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

int64_t steady_now_ns() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
}

namespace {
constexpr double kCapture = 0.09;    // s of IQ per scan step (60 ms acquisition + ~300 lines)
constexpr double kPsdSpan = 0.012;   // s of it for the spectrum
constexpr int64_t kSnrEveryMs = 500;  // live SNR while watching (~2 % of a core at 20 MS/s)
constexpr double kSnrSpan = 8e6;      // +- span the BW20 RX filter passes flat (-3 dB at ~9.2 MHz)
// Off-centre tuning at 40 MS/s: how far beside the pilot the hardware centre goes (Radio::offset_centre). The
// video swings about +-2.5 MHz around its carrier; this keeps that clear of the DC point and inside the flat band.
constexpr double kOffsetAim40 = 6e6;
// The bulk-IN transfers a watch at 40 MS/s on USB 3 keeps posted, where wifi-sdr posts 256. On a phone the stream
// thread is kept from the processor many times a second, for milliseconds at a time, and meanwhile the adapter
// fills what is posted: 256 transfers hold 10.5 ms of a 40 MS/s stream, 768 hold 31.5. With nothing left to fill,
// the chip's packet engine wedges or the bank is late, and banks are lost (MEASURED 2026-12-08 on a Pixel 8 Pro, not
// throttled: 18 a minute with 768 against 183). What it costs: a bank that waited comes that much later, where
// before it did not come at all; and every start of the stream posts them all (29 ms against 10), which is why a
// scan's and a sweep's steps, each a new start, keep wifi-sdr's number. So does 20 MS/s, where 256 hold 21 ms and
// nothing was lost. What this was measured against on the phones is in patches/c2h-wedge.md ("The posted transfers
// of a 40 MS/s watch").
constexpr int kWatchDepth40 = 768;

// The bulk-IN transfers a stream keeps posted (wsdr::RxSettings::depth; 0: wifi-sdr's own number). deep: it is the
// stream of a watch at 40 MS/s on USB 3. The debug switch WSDR_URB_DEPTH (the "env" extra) says the number instead,
// for every stream (at most 1024).
int posted_transfers(bool deep) {
  if (const char *d = std::getenv("WSDR_URB_DEPTH")) return std::max(0, std::atoi(d));
  return deep ? kWatchDepth40 : 0;
}

// A step's samples as a spectrum (Psd::db(): fftshifted, kFs wide, dB).
std::vector<float> spectrum_db(const std::vector<cf> &x) {
  Psd psd(1024);
  psd.add(x.data(), x.size());
  return psd.db();
}

// n of a bank's 64-bit words at p as samples of one path: its I in the 12 bits from kShift up, its Q in the next 12
// (la_i / la_q). (The shift a constant: with it a variable the loop shifts every word once more.)
template <int kShift>
void unpack_words(const uint8_t *p, size_t n, cf *out) {
  for (size_t i = 0; i < n; i++) {
    uint64_t w;
    std::memcpy(&w, p + 8 * i, 8);
    w >>= kShift;
    out[i] = cf(static_cast<float>(wsdr::la_i(w)), static_cast<float>(wsdr::la_q(w)));
  }
}

// The same of path A (0: I [11:0], Q [23:12]) or path B (1: the same 24 bits up, kDmaBothPaths8822b).
void unpack_path(int path, const uint8_t *p, size_t n, cf *out) {
  if (path)
    unpack_words<24>(p, n, out);
  else
    unpack_words<0>(p, n, out);
}

// A watched bank's words as the combiner's two paths (Combiner::Paths): a stretch of a path is unpacked when the
// combiner asks for it. On the way the gain's watch has its samples of each path looked through
// (GainControl::look): every one of them once and in the bank's order, whatever the combiner asks for twice or not
// at all (in select mode it leaves most of the path it does not use alone).
class BankPaths final : public Combiner::Paths {
public:
  BankPaths(const uint8_t *words, size_t ns) : _words(words), _ns(ns) {}
  void fetch(int path, size_t from, size_t n, cf *out) override {
    unpack_path(path, _words + 8 * from, n, out);
    if (from + n <= _seen[path]) return;  // (looked through before)
    look_up_to(path, from);
    const size_t next = to_look_at(_seen[path]);
    if (next < from + n) GainControl::look(out + (next - from), from + n - next, _looked[path]);
    _seen[path] = from + n;
  }
  // What the gain's watch reads of a path, once the combiner has had the bank.
  const GainControl::Looked &looked(int path) {
    look_up_to(path, _ns);
    return _looked[path];
  }

private:
  static constexpr size_t kStride = GainControl::kStride;
  // The first sample from `at` on that the gain's watch looks at.
  static size_t to_look_at(size_t at) { return (at + kStride - 1) / kStride * kStride; }
  // The path looked through up to sample `to`, where the combiner did not ask for what lies before it: the
  // samples to look at picked out of the words (kSome: those of one of select mode's blocks at a time).
  void look_up_to(int path, size_t to) {
    constexpr size_t kSome = Combiner::kBlock / kStride;
    uint8_t words[8 * kSome];
    float picked[2 * kSome];  // (floats: nothing fills them first, as it would samples)
    cf *const some = reinterpret_cast<cf *>(picked);
    size_t i = to_look_at(_seen[path]);
    while (i < to) {
      size_t k = 0;
      for (; k < kSome && i < to; k++, i += kStride) std::memcpy(words + 8 * k, _words + 8 * i, 8);
      unpack_path(path, words, k, some);
      GainControl::look(some, k, _looked[path], 1);
    }
    _seen[path] = std::max(_seen[path], to);
  }

  const uint8_t *_words;
  size_t _ns;  // samples in the bank
  GainControl::Looked _looked[2];
  size_t _seen[2] = {0, 0};  // how far into the bank each path is looked through
};

// The receiver's reason for stopping, as the fallback rules know it (they build without wifi-sdr).
FallbackPolicy::Stopped stopped_of(wsdr::RxGaveUp g) {
  switch (g) {
    case wsdr::RxGaveUp::Wedged: return FallbackPolicy::Stopped::Wedged;
    case wsdr::RxGaveUp::StreamFailing: return FallbackPolicy::Stopped::StreamFailing;
    case wsdr::RxGaveUp::No: break;
  }
  return FallbackPolicy::Stopped::Other;
}
}  // namespace

Radio::Radio(FrameSink frames, LineSink lines) : _gate(std::move(frames)), _line_sink(std::move(lines)) {
  _gate.set_diagnostics_enabled(false);
}

Radio::~Radio() {
  diagnostic_finish("", nullptr);
  close();
}

namespace {
#if defined(__linux__)
bool read_proc_kib_value(const char *key, uint64_t &bytes) {
  FILE *status = std::fopen("/proc/self/status", "r");
  if (!status) return false;
  char line[256];
  bool found = false;
  while (std::fgets(line, sizeof(line), status)) {
    unsigned long long kib = 0;
    if (std::sscanf(line, key, &kib) == 1) {
      bytes = static_cast<uint64_t>(kib) * 1024ULL;
      found = true;
      break;
    }
  }
  std::fclose(status);
  return found;
}

bool read_numeric_file(const std::string &path, uint64_t &value) {
  FILE *file = std::fopen(path.c_str(), "r");
  if (!file) return false;
  char text[128]{};
  const bool read = std::fgets(text, sizeof(text), file) != nullptr;
  std::fclose(file);
  if (!read || text[0] == '-' || text[0] == '\0' || text[0] == 'm') return false;
  char *end = nullptr;
  const unsigned long long parsed = std::strtoull(text, &end, 10);
  if (end == text) return false;
  value = static_cast<uint64_t>(parsed);
  return true;
}

bool read_cgroup_memory_budget(uint64_t &limit, uint64_t &usage) {
  FILE *groups = std::fopen("/proc/self/cgroup", "r");
  if (!groups) return false;
  char line[1024];
  std::string v2_path;
  std::string v1_path;
  while (std::fgets(line, sizeof(line), groups)) {
    char *first = std::strchr(line, ':');
    if (!first) continue;
    char *second = std::strchr(first + 1, ':');
    if (!second) continue;
    *second = '\0';
    const std::string controllers(first + 1);
    std::string path(second + 1);
    while (!path.empty() && (path.back() == '\n' || path.back() == '\r')) path.pop_back();
    if (controllers.empty()) v2_path = path;
    else if (controllers.find("memory") != std::string::npos) v1_path = path;
  }
  std::fclose(groups);

  // cgroup v2: the process's own memory.max/current includes its descendants.
  if (!v2_path.empty() && v2_path.find("..") == std::string::npos) {
    const std::string root = "/sys/fs/cgroup" + v2_path;
    if (read_numeric_file(root + "/memory.max", limit) &&
        read_numeric_file(root + "/memory.current", usage)) return true;
  }
  // cgroup v1 is mounted at different locations across Android/Linux distributions.
  if (!v1_path.empty() && v1_path.find("..") == std::string::npos) {
    const std::string suffix = v1_path + "/memory.limit_in_bytes";
    const std::string usage_suffix = v1_path + "/memory.usage_in_bytes";
    for (const std::string &root : {std::string("/sys/fs/cgroup/memory"),
                                    std::string("/dev/memcg"),
                                    std::string("/sys/fs/cgroup")}) {
      uint64_t candidate_limit = 0, candidate_usage = 0;
      if (read_numeric_file(root + suffix, candidate_limit) &&
          read_numeric_file(root + usage_suffix, candidate_usage) &&
          candidate_limit < (1ULL << 60)) {
        limit = candidate_limit;
        usage = candidate_usage;
        return true;
      }
    }
  }
  return false;
}

uint64_t diagnostic_process_memory_budget_bytes() {
  uint64_t virtual_bytes = 0;
  const bool have_virtual_bytes = read_proc_kib_value("VmSize: %llu kB", virtual_bytes);

  uint64_t address_limit_bytes = UINT64_MAX;
  struct rlimit address_limit {};
  // RLIMIT_AS is independent of procfs visibility: always inspect it, and let
  // the budget helper fail closed if a finite limit exists but VmSize is absent.
  if (::getrlimit(RLIMIT_AS, &address_limit) == 0 && address_limit.rlim_cur != RLIM_INFINITY)
    address_limit_bytes = static_cast<uint64_t>(address_limit.rlim_cur);

  uint64_t cgroup_limit_bytes = UINT64_MAX;
  uint64_t cgroup_usage_bytes = 0;
  if (!read_cgroup_memory_budget(cgroup_limit_bytes, cgroup_usage_bytes))
    cgroup_limit_bytes = UINT64_MAX;

  FILE *meminfo = std::fopen("/proc/meminfo", "r");
  if (!meminfo) return 0;
  char line[256];
  unsigned long long available_kib = 0;
  while (std::fgets(line, sizeof(line), meminfo)) {
    if (std::sscanf(line, "MemAvailable: %llu kB", &available_kib) == 1) break;
  }
  std::fclose(meminfo);
  if (available_kib == 0) {
    KP_LOGI("diagnostics: memory preflight unavailable (VmSize=%s, RLIMIT_AS=%llu, cgroup_limit=%llu, cgroup_usage=%llu, MemAvailable=unavailable)",
            have_virtual_bytes ? "known" : "unavailable",
            static_cast<unsigned long long>(address_limit_bytes),
            static_cast<unsigned long long>(cgroup_limit_bytes),
            static_cast<unsigned long long>(cgroup_usage_bytes));
    return 0;
  }
  const uint64_t system_available = static_cast<uint64_t>(available_kib) * 1024ULL;
  const uint64_t budget = diagnostic_remaining_memory_budget(
      virtual_bytes, address_limit_bytes, cgroup_limit_bytes, cgroup_usage_bytes,
      system_available, have_virtual_bytes);
  KP_LOGI("diagnostics: memory preflight VmSize=%llu (known=%d), RLIMIT_AS=%llu, cgroup_limit=%llu, cgroup_usage=%llu, MemAvailable=%llu, budget=%llu",
          static_cast<unsigned long long>(virtual_bytes), have_virtual_bytes ? 1 : 0,
          static_cast<unsigned long long>(address_limit_bytes),
          static_cast<unsigned long long>(cgroup_limit_bytes),
          static_cast<unsigned long long>(cgroup_usage_bytes),
          static_cast<unsigned long long>(system_available),
          static_cast<unsigned long long>(budget));
  return budget;
}
#endif  // defined(__linux__)
}  // namespace

std::string Radio::diagnostic_start(int mode) {
  {
    std::lock_guard<std::mutex> state(_m);
    if (!_open) return "receiver_closed";
  }
  if (mode != 0 && mode != 1) return "invalid_mode";
  const bool byte_mode = mode == 1;
  const size_t capacity = byte_mode ? kDiagnostic24MiBCapacityBytes : kDiagnosticCapacityBytes;
  const uint64_t payload_limit = byte_mode ? kDiagnosticByteBudgetBytes :
      kDiagnosticMaxSampleRate * kDiagnosticBytesPerSample * 5ULL;
  std::lock_guard<std::mutex> lock(_diagnostic_m);
  // close() publishes _stop before taking this same mutex. Recheck after acquiring
  // it so a start that lost the close race cannot allocate a large staging buffer
  // or reactivate diagnostics on a receiver whose shutdown is already in progress.
  if (!diagnostic_receiver_accepts_start(true, _stop.load(std::memory_order_acquire))) return "receiver_closed";
  const bool was_active = _diagnostic_active.exchange(false, std::memory_order_seq_cst);
  if (was_active) {
    const int64_t stopped_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    _diagnostic_end_ns.store(stopped_ns, std::memory_order_relaxed);
    _diagnostic_stop_reason.store(4, std::memory_order_relaxed);
  }
  while (_diagnostic_producers.load(std::memory_order_seq_cst) != 0 ||
         _diagnostic_timing_producers.load(std::memory_order_seq_cst) != 0)
    std::this_thread::yield();
  // A repeated native start discards any unexported previous session before reserving the new mode.
  std::vector<uint8_t>().swap(_diagnostic_bytes);
  _diagnostic_size = 0;
  _diagnostic_payload_bytes = 0;
  _diagnostic_sample_count = 0;

  // Refuse before capture unless the selected mode's complete staging buffer plus a 256 MiB
  // operating margin is available. The 24 MiB mode never reserves the five-second buffer.
  constexpr uint64_t kMemorySafetyMargin = 256ULL * 1024ULL * 1024ULL;
  #if defined(__linux__)
  const uint64_t available_budget = diagnostic_process_memory_budget_bytes();
  const uint64_t required_budget = static_cast<uint64_t>(capacity) + kMemorySafetyMargin;
  if (available_budget < required_budget) {
    KP_LOGI("diagnostics: start rejected: insufficient memory budget=%llu required=%llu",
            static_cast<unsigned long long>(available_budget),
            static_cast<unsigned long long>(required_budget));
    return "insufficient_memory";
  }
#else
  return "memory_preflight_unsupported";
#endif
  try {
    std::vector<uint8_t> fresh;
    // resize value-initializes and touches the complete buffer before the recording trigger. The
    // USB callback only memcpy()s into already committed storage; it never grows the vector.
    fresh.resize(capacity);
    _diagnostic_bytes.swap(fresh);
    _diagnostic_size = 0;
    _diagnostic_payload_bytes = 0;
    _diagnostic_sample_count = 0;
    _diagnostic_sample_gaps = 0;
    _diagnostic_first_sample_ns = 0;
    _diagnostic_last_sample_ns = 0;
    _diagnostic_last_sample_period_ns = 0;
    _diagnostic_sample_timeline.reset();
  } catch (const std::bad_alloc &) {
    KP_LOGI("diagnostics: start rejected: raw staging allocation failed (%llu bytes)",
            static_cast<unsigned long long>(capacity));
    return "allocation_failed";
  } catch (const std::exception &error) {
    KP_LOGI("diagnostics: start rejected: raw staging allocation error: %s", error.what());
    return "allocation_failed";
  } catch (...) {
    KP_LOGI("diagnostics: start rejected: unknown raw staging allocation error");
    return "allocation_failed";
  }
  _diagnostic_dropped.store(0, std::memory_order_relaxed);
  _diagnostic_dropped_bytes.store(0, std::memory_order_relaxed);
  _diagnostic_dsp_demod.reset();
  _diagnostic_decoder_a.reset();
  _diagnostic_decoder_b.reset();
  _diagnostic_bank_queue.reset();
  _diagnostic_decode_queue.reset();
  _diagnostic_fusion_queue_a.reset();
  _diagnostic_fusion_queue_b.reset();
  _diagnostic_bank_dropped.store(0, std::memory_order_relaxed);
  _diagnostic_decode_dropped_a.store(0, std::memory_order_relaxed);
  _diagnostic_last_bank_drop_ns.store(0, std::memory_order_relaxed);
  _diagnostic_last_decode_drop_a_ns.store(0, std::memory_order_relaxed);
  _diagnostic_last_decode_drop_b_ns.store(0, std::memory_order_relaxed);
  _diagnostic_decode_dropped_b.store(0, std::memory_order_relaxed);
  _diagnostic_decoder_line_a.reset();
  _diagnostic_decoder_line_b.reset();
  _diagnostic_fusion.reset();
  _diagnostic_frame_output.reset();
  _diagnostic_sequence_gaps.store(0, std::memory_order_relaxed);
  _diagnostic_have_saved = false;
  _diagnostic_mode.store(mode, std::memory_order_relaxed);
  _diagnostic_stop_reason.store(0, std::memory_order_relaxed);
  _diagnostic_payload_limit_bytes.store(payload_limit, std::memory_order_relaxed);
  const auto now = std::chrono::steady_clock::now().time_since_epoch();
  const int64_t start_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
  _diagnostic_start_ns.store(start_ns, std::memory_order_relaxed);
  _diagnostic_end_ns.store(byte_mode ? 0 : start_ns + static_cast<int64_t>(kDiagnosticDurationNs),
                           std::memory_order_relaxed);
  _diagnostic_last_bank_ns.store(start_ns, std::memory_order_relaxed);
  _diagnostic_active.store(true, std::memory_order_seq_cst);
  KP_LOGI("diagnostics: %s raw capture started (capacity=%llu bytes, payload limit=%llu bytes)",
          byte_mode ? "24 MiB" : "five-second",
          static_cast<unsigned long long>(capacity),
          static_cast<unsigned long long>(payload_limit));
  return "ok";
}

bool Radio::diagnostic_finish(const std::string &path, uint64_t *written_bytes) {
  std::lock_guard<std::mutex> lock(_diagnostic_m);
  const bool was_active = _diagnostic_active.exchange(false, std::memory_order_seq_cst);
  if (was_active) {
    const int64_t stopped_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const int mode = _diagnostic_mode.load(std::memory_order_relaxed);
    const int64_t deadline_ns = _diagnostic_end_ns.load(std::memory_order_relaxed);
    if (mode == 0 && deadline_ns > 0 && stopped_ns >= deadline_ns) {
      _diagnostic_end_ns.store(deadline_ns, std::memory_order_relaxed);
      _diagnostic_stop_reason.store(1, std::memory_order_relaxed);
    } else {
      _diagnostic_end_ns.store(stopped_ns, std::memory_order_relaxed);
      _diagnostic_stop_reason.store(4, std::memory_order_relaxed);
    }
  }
  while (_diagnostic_producers.load(std::memory_order_seq_cst) != 0 ||
         _diagnostic_timing_producers.load(std::memory_order_seq_cst) != 0)
    std::this_thread::yield();
  if (written_bytes) *written_bytes = _diagnostic_size;
  if (path.empty()) {
    std::vector<uint8_t>().swap(_diagnostic_bytes);
    _diagnostic_size = 0;
    _diagnostic_payload_bytes = 0;
    _diagnostic_sample_count = 0;
    _diagnostic_first_sample_ns = 0;
    _diagnostic_last_sample_ns = 0;
    _diagnostic_last_sample_period_ns = 0;
    if (_diagnostic_stop_reason.load(std::memory_order_relaxed) == 0)
      _diagnostic_stop_reason.store(4, std::memory_order_relaxed);
    return true;  // cancel/stop without exporting a raw file
  }
  const std::string temporary = path + ".tmp";
  FILE *out = std::fopen(temporary.c_str(), "wb");
  if (!out) {
    std::remove(temporary.c_str());
    std::vector<uint8_t>().swap(_diagnostic_bytes);
    return false;
  }
  const size_t expected = _diagnostic_size;
  const size_t written = expected == 0 ? 0 : std::fwrite(_diagnostic_bytes.data(), 1, expected, out);
  const bool flushed = std::fflush(out) == 0;
#if defined(__linux__)
  const bool synced = flushed && ::fsync(::fileno(out)) == 0;
#else
  const bool synced = flushed;
#endif
  const bool closed = std::fclose(out) == 0;
  if (written != expected || !flushed || !synced || !closed || std::rename(temporary.c_str(), path.c_str()) != 0) {
    std::remove(temporary.c_str());
    std::vector<uint8_t>().swap(_diagnostic_bytes);
    return false;
  }
  std::vector<uint8_t>().swap(_diagnostic_bytes);
  return true;
}

std::string Radio::diagnostic_state_json() {
  std::lock_guard<std::mutex> capture_lock(_diagnostic_m);
  const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
  bool active = _diagnostic_active.load(std::memory_order_seq_cst);
  const int mode = _diagnostic_mode.load(std::memory_order_relaxed);
  if (active && mode == 1) {
    const int64_t last_bank_ns = _diagnostic_last_bank_ns.load(std::memory_order_relaxed);
    // A disconnected or stalled input must not leave the dynamic-duration worker waiting forever.
    constexpr int64_t kInputStallTimeoutNs = 1'000'000'000LL;
    if (now_ns - last_bank_ns >= kInputStallTimeoutNs) {
      _diagnostic_end_ns.store(now_ns, std::memory_order_relaxed);
      _diagnostic_stop_reason.store(3, std::memory_order_relaxed);
      _diagnostic_active.store(false, std::memory_order_seq_cst);
      active = false;
      KP_LOGW("diagnostics: 24 MiB capture stopped after 1 s without input");
    }
  }
  const int64_t start_ns = _diagnostic_start_ns.load(std::memory_order_relaxed);
  const int64_t end_ns = _diagnostic_end_ns.load(std::memory_order_relaxed);
  const int64_t elapsed_ns = std::max<int64_t>(0, (active ? now_ns : end_ns) - start_ns);
  const int reason = _diagnostic_stop_reason.load(std::memory_order_relaxed);
  const char *reason_name = reason == 1 ? "time_limit" : reason == 2 ? "byte_budget" :
      reason == 3 ? "input_stalled" : reason == 4 ? "cancelled" : "running";
  return std::string("{\"active\":") + (active ? "true" : "false") +
      ",\"mode\":\"" + (mode == 1 ? "24_mib" : "five_seconds") +
      "\",\"stop_reason\":\"" + reason_name +
      "\",\"elapsed_ns\":" + std::to_string(elapsed_ns) +
      ",\"payload_bytes\":" + std::to_string(_diagnostic_payload_bytes.load(std::memory_order_relaxed)) +
      ",\"target_payload_bytes\":" + std::to_string(_diagnostic_payload_limit_bytes.load(std::memory_order_relaxed)) + "}";
}

bool Radio::is_open() const {
  std::lock_guard<std::mutex> l(_m);
  return _open;
}

bool Radio::superspeed() const {
  std::lock_guard<std::mutex> l(_m);
  return _superspeed;
}

bool Radio::dead() const {
  std::lock_guard<std::mutex> l(_m);
  return _dead;
}

void Radio::open(int fd) {
  _fusion_init_failed.store(false, std::memory_order_release);
  close();
  _live_sample_timeline.reset();
  auto log = std::make_shared<Logger>();
  auto rx = std::make_unique<wsdr::Receiver>(log);
  wsdr::RxSettings s;
  s.freq = 5769e6;
  s.rate_sel = 1;  // 40 MS/s
  s.wide = true;
  s.agc = false;  // never the chip's own gain control (gain_control.h)
  s.gain_db = GainControl::kScan;
  s.depth = posted_transfers(false);  // (no watch's stream yet)
  KP_LOGI("radio: opening adapter (%s)", fd >= 0 ? "Android fd" : "bus scan");
  rx->open(wsdr::kPid8812bu, s, -1, {}, fd);
  const auto caps = rx->caps();
  KP_LOGI("radio: %s, USB %s, fastest continuous rate %.1f MS/s", caps.chip.c_str(), caps.superspeed ? "3" : "2",
          wsdr::Receiver::rate_of(caps.min_rate_sel) / 1e6);
  if (!caps.superspeed) {
    // 40 MS/s does not stream on USB 2; open at a rate it can, so the stream still comes up for diagnostics
    s.rate_sel = caps.min_rate_sel;
    rx->set(s);
  }
  {
    std::lock_guard<std::mutex> l(_m);
    _superspeed = caps.superspeed;
    _chip = caps.chip;
    _gain_max = caps.gain_max;
    _paths = caps.paths;
    _open = true;
    _mode = Mode::Idle;
  _audio_streaming.store(false, std::memory_order_release);
    _mode_epoch++;
    _hdz_lost = 0;
    _req_hz = s.freq;
    _req_rate = s.rate_sel;
    _fb.adapter_opened();
    _dead = false;
    _wedged = false;
  }
  _banks = 0;
  _dropped = 0;
  _cores_back = 0;
  _stream_account.restart();  // this open's stream thread is a new one
  _stop = false;
  {
    std::lock_guard<std::mutex> l(_rxm);
    _rx = std::move(rx);
  }
  _decq.reset_dropped();
  _decq_b.reset_dropped();
  for (auto &load : _worker_load) load.store(0, std::memory_order_relaxed);
  _gate.reset();
  _faults_seen = 0;
  _started = false;
  _audio_wakeup_pending.store(false, std::memory_order_release);
  _audio_worker = std::thread([this] { audio_loop(); });
  _dsp = std::thread([this] { dsp_loop(); });
  _decoder = std::thread([this] { decode_loop(0); });
  _decoder_b = std::thread([this] { decode_loop(1); });
  _fusion_worker = std::thread([this] { fusion_loop(); });
  _rx->start([this](const uint8_t *b, size_t n, const wsdr::BankMeta &m) { on_bank(b, n, m); });
  _started = true;
}

void Radio::close() {
  _audio_streaming.store(false, std::memory_order_release);
  _stop = true;
  kick_fusion_worker();
  _audio_wakeup.release();
  _qcv.notify_all();
  if (_rx) _rx->stop();
  // A receiver stop ends capture but preserves already staged bytes for the diagnostics worker to export.
  // Freeing the buffer here would silently erase a valid partial capture before Android can record its stop reason.
  {
    std::lock_guard<std::mutex> capture_lock(_diagnostic_m);
    if (_diagnostic_active.exchange(false, std::memory_order_seq_cst)) {
      const int64_t stopped_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
      _diagnostic_end_ns.store(stopped_ns, std::memory_order_relaxed);
      _diagnostic_stop_reason.store(3, std::memory_order_relaxed);
    }
    while (_diagnostic_producers.load(std::memory_order_seq_cst) != 0 ||
           _diagnostic_timing_producers.load(std::memory_order_seq_cst) != 0)
      std::this_thread::yield();
  }
  if (_dsp.joinable()) _dsp.join();
  end_hdz();
  _decq.wake();
  _decq_b.wake();
  _fusionq.wake();
  if (_decoder.joinable()) _decoder.join();
  if (_decoder_b.joinable()) _decoder_b.join();
  _fusionq.wake();
  if (_fusion_worker.joinable()) _fusion_worker.join();
  if (_audio_worker.joinable()) _audio_worker.join();
  // The audio worker may exit on stop with bounded input blocks still queued. Return their moved
  // decoder buffers before the next open so a closed radio retains no stale audio backlog.
  AudioDemodBlock pending_audio;
  while (_audio_blocks_a.pop(pending_audio)) _decq.recycle(std::move(pending_audio.samples));
  while (_audio_blocks_b.pop(pending_audio)) _decq_b.recycle(std::move(pending_audio.samples));
  // Invalidate queued PCM from the previous watch; generation tags make stale samples unplayable without cross-thread reset.
  _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
  _audio_seen_epoch = ~0ull;
  _audio_last_source = -1;
  _audio_last_pcm = 0;
  _decq.clear();
  _decq_b.clear();
  _fusionq.clear();
  _fe.reset();
  _fe_b.reset();
  _fusion_context.reset();
  _rec.close();  // a recording cut short: what was written stays, without its .json
  // out of status_json()'s sight first, then closed: closing can take a while, and a status poll (the app's
  // main thread) must not wait for it
  std::unique_ptr<wsdr::Receiver> rx;
  {
    std::lock_guard<std::mutex> l(_rxm);
    rx = std::move(_rx);
  }
  if (rx) {
    rx->close();
    rx.reset();
    KP_LOGI("radio: closed");
  }
  {
    std::lock_guard<std::mutex> l(_m);
    _open = false;
    _mode = Mode::Idle;
    _bank_diversity = Diversity::Off;
    _comb_status = ComboStatus{};
    _fusion_status = FusionStatus{};
  }
  std::lock_guard<std::mutex> q(_qm);
  _q.clear();
}

// Receiver stream thread: copy only.
void Radio::on_bank(const uint8_t *b, size_t n, const wsdr::BankMeta &m) {
  const bool trace = _line_capture_enabled.load(std::memory_order_acquire);
  PipelineTiming timing;
  timing.bank_sequence = m.seq;
  timing.bank_generation = m.gen;
  timing.bank_sample_count = n / 8;
  timing.sample_rate_hz = m.fs;
  timing.adapter_end_us = static_cast<double>(m.end_us);
  if (trace) timing.bank_callback_ns = steady_now_ns();
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  // Adapter end_us corrects device-side packet shipping, but callback arrival still contains
  // variable host USB scheduling delay. Use it only to anchor/re-anchor the stream; sequence
  // and bank sample count advance the live decoder clock between contiguous banks.
  const double observed_t_sampled = now - m.end_us * 1e-6;
  const int64_t observed_last_sample_ns =
      static_cast<int64_t>(std::llround(observed_t_sampled * 1e9));
  bool sample_clock_contiguous = false;
  const int64_t normalized_last_sample_ns = normalize_bank_last_sample_ns(
      _live_sample_timeline, observed_last_sample_ns, m.gen, m.seq, n / 8,
      m.fs, sample_clock_contiguous);
  const double t_sampled = static_cast<double>(normalized_last_sample_ns) * 1e-9;
  if (_diagnostic_active.load(std::memory_order_acquire))
    _diagnostic_last_bank_ns.store(static_cast<int64_t>(now * 1e9), std::memory_order_relaxed);
  if (trace) timing.bank_sample_time_estimate_ns = normalized_last_sample_ns;
  thread_local StreamThread self;  // at this thread's first bank (every open's receiver has a thread of its own)
  if (ThreadCost cost; self.tick(now, &cost)) _stream_account.note(cost, now, _banks.load());
  std::vector<uint8_t> v;
  {
    std::lock_guard<std::mutex> l(_qm);
    if (!_pool.empty()) {
      v = std::move(_pool.back());
      _pool.pop_back();
    }
  }
  v.assign(b, b + n);
  {
    std::lock_guard<std::mutex> l(_qm);
    if (_q.size() >= _qcap) {
      _pool.push_back(std::move(_q.front().data));
      _q.pop_front();
      _dropped++;
      if (_diagnostic_active.load(std::memory_order_acquire)) {
        _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
        if (_diagnostic_active.load(std::memory_order_acquire)) {
          _diagnostic_bank_dropped.fetch_add(1, std::memory_order_relaxed);
          _diagnostic_last_bank_drop_ns.store(diagnostic_now_ns(), std::memory_order_relaxed);
        }
        _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
      }
    }
    Bank bank{std::move(v), m.seq, m.gen, m.fs, m.centre_hz, m.shift_hz, t_sampled, m.gain_db};
    if (trace) timing.bank_enqueue_ns = steady_now_ns();
    bank.pipeline_timing = timing;  // retain bank/sample identity even if capture starts while this bank is queued
    _q.push_back(std::move(bank));
    if (_diagnostic_active.load(std::memory_order_acquire)) {
      _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
      if (_diagnostic_active.load(std::memory_order_acquire)) _diagnostic_bank_queue.observe(_q.size());
      _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
    }
  }

  // During either explicit diagnostic mode, append directly into its fully preallocated RAM
  // staging vector. No worker thread drains it and no disk operation occurs until diagnostic_finish().
  if (_diagnostic_active.load(std::memory_order_seq_cst)) {
    _diagnostic_producers.fetch_add(1, std::memory_order_seq_cst);
    if (_diagnostic_active.load(std::memory_order_seq_cst)) {
      const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
      const int64_t start_ns = _diagnostic_start_ns.load(std::memory_order_relaxed);
      const int64_t end_ns = _diagnostic_end_ns.load(std::memory_order_relaxed);
      const bool byte_mode = _diagnostic_mode.load(std::memory_order_relaxed) == 1;
      const uint64_t payload_limit = _diagnostic_payload_limit_bytes.load(std::memory_order_relaxed);
      const int64_t last_sample_ns = observed_last_sample_ns;
      if (!std::isfinite(m.fs) || m.fs <= 0.0 || m.fs > kDiagnosticMaxSampleRate || n == 0 ||
          !diagnostic_raw_bank_size_valid(n, kDiagnosticMaxBankSamples, kDiagnosticBytesPerSample) ||
          n > UINT32_MAX) {
        _diagnostic_dropped.fetch_add(1, std::memory_order_relaxed);
        _diagnostic_dropped_bytes.fetch_add(n + kDiagnosticHeaderBytes, std::memory_order_relaxed);
      } else {
        const uint64_t sample_count = n / kDiagnosticBytesPerSample;
        const int64_t sample_period_ns = static_cast<int64_t>(1e9 / m.fs);
        const int64_t observed_first_sample_ns = last_sample_ns - static_cast<int64_t>(
            (static_cast<double>(sample_count - 1) * 1e9) / m.fs);
        bool same_generation_contiguous = false;
        const int64_t bank_first_sample_ns = _diagnostic_sample_timeline.normalize_first_sample_ns(
            observed_first_sample_ns, m.gen, m.seq, sample_count, m.fs,
            same_generation_contiguous);
        const int64_t bank_last_sample_ns = bank_first_sample_ns + static_cast<int64_t>(
            (static_cast<double>(sample_count - 1) * 1e9) / m.fs);
        const int64_t clip_end_ns = byte_mode ? bank_last_sample_ns + 1'000'000'000LL : end_ns;
        const DiagnosticSampleWindow window = diagnostic_clip_sample_window(
            sample_count, bank_last_sample_ns, m.fs, start_ns, clip_end_ns);
        const uint64_t first_index = window.first_index;
        uint64_t end_index = window.end_index;
        const uint64_t time_window_samples = end_index > first_index ? end_index - first_index : 0;
        const uint64_t saved_payload_bytes = _diagnostic_payload_bytes.load(std::memory_order_relaxed);
      const uint64_t remaining_payload = saved_payload_bytes < payload_limit
            ? payload_limit - saved_payload_bytes : 0;
        const uint64_t budget_samples = byte_mode
            ? diagnostic_budget_sample_count(remaining_payload, time_window_samples, kDiagnosticBytesPerSample)
            : time_window_samples;
        end_index = std::min<uint64_t>(end_index, first_index + budget_samples);
        const uint64_t kept_samples = end_index > first_index ? end_index - first_index : 0;
        const size_t payload_size = static_cast<size_t>(kept_samples * kDiagnosticBytesPerSample);
        const bool budget_boundary = byte_mode && payload_size > 0 &&
            saved_payload_bytes + payload_size == payload_limit;
        const size_t capture_capacity = byte_mode ? kDiagnostic24MiBCapacityBytes : kDiagnosticCapacityBytes;
        if (payload_size > 0) {
          uint32_t flags = 0;
          if (_diagnostic_have_saved) {
            const DiagnosticSequenceGap gap = diagnostic_sequence_gap(
                _diagnostic_last_saved_gen, _diagnostic_last_saved_seq, m.gen, m.seq);
            if (gap.discontinuity) {
              flags |= 1u;
              _diagnostic_sequence_gaps.fetch_add(gap.missing, std::memory_order_relaxed);
            }
          }
          const int64_t first_kept_ns = bank_first_sample_ns + static_cast<int64_t>(
              (static_cast<double>(first_index) * 1e9) / m.fs);
          if (budget_boundary) flags |= 4u;  // final record is clipped exactly at the 24 MiB payload boundary
          // Sequence/generation changes are recorded independently below. Only a rate change
          // inside one generation is an additional sample-clock discontinuity; callback timing
          // jitter is deliberately not treated as missing IQ samples.
          if (_diagnostic_sample_timeline.valid &&
              _diagnostic_sample_timeline.generation == m.gen &&
              m.seq == _diagnostic_sample_timeline.sequence + 1 &&
              !same_generation_contiguous) {
            ++_diagnostic_sample_gaps;
            flags |= 2u;
          }
          const uint8_t *payload = b + first_index * kDiagnosticBytesPerSample;
          const size_t record_bytes = kDiagnosticHeaderBytes + payload_size;
          if (diagnostic_append_sdfp_v2_record(
                  _diagnostic_bytes.data(), capture_capacity, _diagnostic_size,
                  m.gen, m.seq, first_kept_ns, m.fs, m.centre_hz, m.shift_hz,
                  static_cast<float>(m.gain_db), flags, payload, payload_size)) {
            _diagnostic_payload_bytes += payload_size;
            if (_diagnostic_sample_count == 0) _diagnostic_first_sample_ns = first_kept_ns;
            _diagnostic_sample_count += kept_samples;
            _diagnostic_last_sample_ns = first_kept_ns + static_cast<int64_t>(
                (static_cast<double>(kept_samples - 1) * 1e9) / m.fs);
            _diagnostic_last_sample_period_ns = sample_period_ns;
            _diagnostic_sample_timeline.commit(
                m.gen, m.seq, sample_count, m.fs, bank_first_sample_ns);
            _diagnostic_last_saved_seq = m.seq;
            _diagnostic_last_saved_gen = m.gen;
            _diagnostic_have_saved = true;
            if (byte_mode && _diagnostic_payload_bytes >= payload_limit) {
              _diagnostic_end_ns.store(now_ns, std::memory_order_relaxed);
              _diagnostic_stop_reason.store(2, std::memory_order_relaxed);
              _diagnostic_active.store(false, std::memory_order_seq_cst);
            }
          } else {
            _diagnostic_dropped.fetch_add(1, std::memory_order_relaxed);
            _diagnostic_dropped_bytes.fetch_add(record_bytes, std::memory_order_relaxed);
          }
        }
      }
      if (!byte_mode && now_ns >= end_ns && _diagnostic_active.load(std::memory_order_relaxed)) {
        _diagnostic_stop_reason.store(1, std::memory_order_relaxed);
        _diagnostic_active.store(false, std::memory_order_seq_cst);
      }
    }
    _diagnostic_producers.fetch_sub(1, std::memory_order_seq_cst);
  }
  _banks++;
  _qcv.notify_one();
}

// The hardware centre on the 5 MHz grid (where the chip's 40 MHz channels put it). At 40 MS/s: the one whose
// distance from the pilot is nearest the aim, either side.
// At 20 MS/s: the one nearest the pilot, which is where the watch is without off-centre tuning. The stream ends
// 10 MHz from its centre (the chip's 20 MHz filter), and a signal ~18 MHz wide loses one side as it sits off the
// middle: up to 3 MHz out the picture is the centred one, at 4 MHz bright colours begin to fade, at 5 MHz they
// wash out (kp_gen's colour bars through kp_replay --as20, its model of that filter; the figures are in
// patches/rate-20-filter.md). The grid offers the pilot one centre at most 2.5 MHz away and
// the next one at least 2.5 MHz away on the other side, so the near one it is; a pilot 2 MHz off the grid has the
// DC point at the edge of its video's swing that way, one on the grid has to live with it in the middle.
double Radio::offset_centre(double hz, double fs) {
  const double c0 = std::round(hz / 5e6) * 5e6;
  if (fs < 40e6) return c0;
  double best = c0, err = 1e18;
  for (int k = -3; k <= 3; k++) {
    const double c = c0 + k * 5e6, e = std::fabs(std::fabs(hz - c) - kOffsetAim40);
    if (e < err) err = e, best = c;
  }
  return best;
}

bool Radio::set_offset_tuning(bool on) {
  std::lock_guard<std::mutex> l(_m);
  if (_offset == on) return false;
  _offset = on;
  return true;
}

void Radio::tune(double hz, int rate_sel, bool watching, Kind kind) {
  wsdr::RxSettings s = _rx->settings();
  s.freq = hz;
  {
    std::lock_guard<std::mutex> l(_m);
    // recomputed on every watching tune, so a 20 MS/s fallback gets the centre for its own rate. Not for HDZero: its
    // 23 MHz would reach past the stream's flat band
    s.centre = watching && kind == Kind::Analog && _offset ? offset_centre(hz, wsdr::Receiver::rate_of(rate_sel)) : 0;
    s.depth = posted_transfers(watching && rate_sel == 1 && _superspeed);
  }
  if (s.centre > 0)
    KP_LOGI("radio: hardware centre %.0f MHz (pilot %+.1f MHz beside it)", s.centre / 1e6, (hz - s.centre) / 1e6);
  s.rate_sel = rate_sel;
  s.wide = true;
  const GainControl::Setting gain = _gain.for_tune(watching);  // by hand, or the app's pick (gain_control.h)
  s.agc = gain.chip;
  s.gain_db = gain.db;
  _rx->set(s);
  std::lock_guard<std::mutex> l(_m);
  _req_hz = hz;
  _req_rate = rate_sel;
}

// The four mode calls do nothing on a radio that is not open, and that is decided under the lock open() and
// close() set _open under: a call that races a close cannot leave the closed radio in its mode.
void Radio::scan(double prefer_hz, Kind prefer_kind) {
  std::lock_guard<std::mutex> l(_m);
  if (!_open) return;
  _resume_hz = prefer_hz > 0 ? prefer_hz : _mode == Mode::Watch ? _watch_hz : 0;
  _resume_kind = prefer_hz > 0 ? prefer_kind : _watch_kind;
  _mode = Mode::Scan;
  _audio_streaming.store(false, std::memory_order_release);
  _mode_epoch++;
  _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
  kick_audio_worker();
  // the status says "scan" from here on: its progress with it, not what the scan before left (the DSP thread
  // sets both again when it takes the scan up, and moves the step on only for the scan it is working on)
  _step = 0;
  _plan_n = ScanPlan::plan().size();
}

void Radio::watch(double hz, Kind kind) {
  std::lock_guard<std::mutex> l(_m);
  if (!_open) return;
  _watch_hz = hz;
  _watch_kind = kind;
  _audio_streaming.store(kind == Kind::Analog, std::memory_order_release);
  _mode = Mode::Watch;
  _mode_epoch++;
  _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
  kick_audio_worker();
}

void Radio::stream_test(int rate_sel, double seconds) {
  std::lock_guard<std::mutex> l(_m);
  if (!_open) return;
  _mode = Mode::Test;
  _audio_streaming.store(false, std::memory_order_release);
  _mode_epoch++;
  _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
  kick_audio_worker();
  _req_rate = rate_sel;
  _test_end_ms = static_cast<int64_t>(seconds * 1000);
}

void Radio::sweep(double lo_hz, double hi_hz) {
  std::lock_guard<std::mutex> l(_m);
  if (!_open) return;
  _sweep.start(lo_hz, hi_hz);
  _mode = Mode::Sweep;
  _audio_streaming.store(false, std::memory_order_release);
  _mode_epoch++;
  _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
  kick_audio_worker();
}

void Radio::idle() {
  std::lock_guard<std::mutex> l(_m);
  if (!_open) return;
  _mode = Mode::Idle;
  _audio_streaming.store(false, std::memory_order_release);
  _mode_epoch++;
  _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
  kick_audio_worker();
}

bool Radio::set_watch_rate(int rate_sel) {
  std::lock_guard<std::mutex> l(_m);
  if (_watch_rate == rate_sel) return false;
  _watch_rate = rate_sel;
  _fb.watch_rate_set();
  return true;
}

void Radio::set_conceal(bool on) { _gate.set_enabled(on); }

void Radio::set_fast_cores(bool on) { _fast_cores = on; }

Radio::ComboStatus Radio::combine_status() {
  std::lock_guard<std::mutex> l(_m);
  return _comb_status;
}

// One path's samples out of a bank's 64-bit words, laid out whole (unpack_words). looked: with what the clipping
// watch reads of them (GainControl::look).
void Radio::unpack(const Bank &b, Path path, std::vector<cf> &out, GainControl::Looked *looked) {
  const size_t ns = b.data.size() / 8;
  out.resize(ns);
  unpack_path(path, b.data.data(), ns, out.data());
  if (looked) GainControl::look(out.data(), ns, *looked);
}

// Path B of the bank in hand, unpacked the first time something asks for it (combining, a recording).
std::vector<cf> &Radio::path_b(const Bank &b) {
  if (!_iqb_fresh) {
    unpack(b, kPathB, _iqb);
    _iqb_fresh = true;
  }
  return _iqb;
}

// The debug recording's share of a watched bank (path A of it is in _iq): both paths as they came in, path B
// unpacked only while a recording writes it.
void Radio::record_bank(const Bank &b) {
  _rec.bank({b.fs, b.centre_hz, b.shift_hz, _gain.asked_db()}, _iq,
            [&]() -> const std::vector<cf> & { return path_b(b); });
}

void Radio::dsp_loop() {
  boost_thread("dsp");
  CoreKeeper cores("dsp", _fast_cores);
  Bank b;
  _load_t0_ms = now_ms();
  while (!_stop) {
    bool none;
    {
      std::unique_lock<std::mutex> l(_qm);
      _qcv.wait_for(l, std::chrono::milliseconds(200), [&] { return !_q.empty() || _stop; });
      if (_stop) break;  // close(): stops the receiver too, which is not a death
      none = _q.empty();
      if (!none) {
        b = std::move(_q.front());
        _q.pop_front();
        if (b.pipeline_timing.bank_callback_ns) b.pipeline_timing.dsp_dequeue_ns = steady_now_ns();
        if (_diagnostic_active.load(std::memory_order_acquire)) {
          _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
          if (_diagnostic_active.load(std::memory_order_acquire)) _diagnostic_bank_queue.observe(_q.size());
          _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
        }
      }
    }
    if (none) {
      // Outside the queue's lock: _m is never taken while holding it. And only once open() has the receiver
      // started: this thread runs before that call, and a receiver not yet running is not one that stopped.
      if (_started && _rx) {
        const wsdr::RxStatus st = _rx->status();
        if (_stop) break;  // close() got in between: it stopped the receiver itself
        note_faults(st);
        if (!st.running) {
          const bool wedged = st.gave_up == wsdr::RxGaveUp::Wedged;
          KP_LOGE("radio: receiver stopped%s: %s", wedged ? " (C2H wedged)" : "", st.error.c_str());
          // nothing restarts it from here: say so, so the app can reopen the adapter (at once, if it wedged)
          std::lock_guard<std::mutex> m(_m);
          _dead = true;
          _wedged = wedged;
          _fb.receiver_stopped(stopped_of(st.gave_up), _mode == Mode::Watch, wsdr::Receiver::rate_of(_req_rate));
          break;
        }
      }
      continue;
    }
    const auto t0 = std::chrono::steady_clock::now();
    Mode mode;
    Kind kind;
    uint64_t epoch;
    {
      std::lock_guard<std::mutex> l(_m);
      mode = _mode;
      kind = _watch_kind;
      epoch = _mode_epoch;
    }
    const bool fresh = epoch != _epoch_seen;
    _epoch_seen = epoch;
    if (fresh) {
      // a mode change: set the radio up for it (a new watch builds a new decoder)
      if (mode != Mode::Watch || kind == Kind::Hdz) {
        _bank_diversity = Diversity::Off;
        std::lock_guard<std::mutex> l(_m);
        _comb_status = ComboStatus{};
        _fusion_status = FusionStatus{};
      }
      _fe.reset();
      _fe_b.reset();
      if (_fusion_context) _fusion_context->deactivate();
      _fusion_context.reset();
      _line_identity_b = {};
      _watch_gen = ~0u;
      end_hdz();
      if (mode != Mode::Watch) _fb.watch_ended();
      switch (mode) {
      case Mode::Watch: begin_watch(); break;
      case Mode::Scan: begin_scan(); break;
      case Mode::Sweep: begin_sweep(); break;
      case Mode::Test: begin_test(); break;
      case Mode::Idle: break;
      }
    }
    switch (mode) {
    case Mode::Watch:
      if (kind == Kind::Hdz) {
        handle_watch_hdz(b);
      } else {
        const bool time_dsp = _diagnostic_active.load(std::memory_order_acquire);
        if (time_dsp) _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
        if (time_dsp && _diagnostic_active.load(std::memory_order_acquire)) {
          const auto stage_start = std::chrono::steady_clock::now();
          handle_watch(b);
          const uint64_t elapsed_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::steady_clock::now() - stage_start).count());
          _diagnostic_dsp_demod.record(elapsed_ns, diagnostic_cpu_core());
        } else {
          handle_watch(b);
        }
        if (time_dsp) _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
      }
      break;
    case Mode::Scan: handle_scan(b); break;
    case Mode::Sweep: handle_sweep(b); break;
    case Mode::Test: handle_test(b); break;
    case Mode::Idle: break;
    }
    {
      std::lock_guard<std::mutex> l(_qm);
      if (_pool.size() < _qcap) _pool.push_back(std::move(b.data));
    }
    _busy_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const int64_t t = now_ms();
    if (t - _load_t0_ms >= 1000) {
      // between two banks: has Android taken the thread's cores off it (a trip out of the app does)?
      if (cores.look()) _cores_back++;
      // the receiver's status once a second, and once for all of this: each read takes its lock
      const wsdr::RxStatus rs = _rx ? _rx->status() : wsdr::RxStatus{};
      if (_rx) note_faults(rs);
      std::lock_guard<std::mutex> l(_m);
      _load = _busy_s / ((t - _load_t0_ms) / 1000.0);
      _busy_s = 0;
      _load_t0_ms = t;
      if (++_status_ticks % 5 == 0 && _mode == Mode::Watch) log_watch(rs);
    }
  }
}

// The four ways into a mode, on the DSP thread, with the first bank after the mode call.

void Radio::begin_watch() {
  double hz;
  int rate;
  Kind kind;
  {
    std::lock_guard<std::mutex> l(_m);
    hz = _watch_hz;
    kind = _watch_kind;
    // 40 MS/s, or 20 MS/s after a fallback. Both on a 40 MHz channel (wifi-sdr RxSettings::wide).
    rate = _fb.rate_for(_watch_rate);
    _snr_db = -1;
  }
  if (kind == Kind::Hdz) return begin_watch_hdz(hz);
  KP_LOGI("radio: watch %.3f MHz at %.0f MS/s", hz / 1e6, wsdr::Receiver::rate_of(rate) / 1e6);
  _fb.watch_started(now_ms());
  _gain.watch_started(hz);
  _snr_psd.reset();
  _snr_t_ms = 0;
  tune(hz, rate, true);
}

void Radio::begin_scan() {
  auto plan = _scan.start();
  _plan_n = plan.size();
  _step = 0;
  {
    std::lock_guard<std::mutex> l(_m);
    _pilots.begin_scan();  // the status lists this scan's pilots from here on
  }
  _hdz_try.clear();
  KP_LOGI("radio: scan, %zu steps", plan.size());
  start_steps(std::move(plan));
}

void Radio::begin_sweep() {
  double lo, hi;
  std::vector<double> plan;
  {
    std::lock_guard<std::mutex> l(_m);
    lo = _sweep.lo();
    hi = _sweep.hi();
    plan = _sweep.pass();
    _band.sweep_started(lo, hi, now_ms());
  }
  KP_LOGI("radio: sweep %.0f..%.0f MHz, %zu steps a pass", lo / 1e6, hi / 1e6, plan.size());
  start_steps(std::move(plan));
  _analysers.sweep_started();
}

void Radio::begin_test() {
  int rate;
  {
    std::lock_guard<std::mutex> l(_m);
    rate = _req_rate;
    _test_result.clear();
  }
  _test_banks = _test_gaps = 0;
  _test_last_seq = 0;
  _test_t0_ms = 0;
  _test_fs = wsdr::Receiver::rate_of(rate);
  KP_LOGI("radio: stream test at %.1f MS/s", _test_fs / 1e6);
  tune(5769e6, rate);
}

void Radio::note_faults(const wsdr::RxStatus &st) {
  if (st.restarts == _faults_seen) return;
  _faults_seen = st.restarts;
  KP_LOGW("radio: stream fault %llu (%llu banks so far, %u repeated starts): %s",
          static_cast<unsigned long long>(st.restarts), static_cast<unsigned long long>(st.banks), st.start_retries,
          st.last_fault.c_str());
}

// A new carrier or rate: a new decoder. No weights or noise estimates from the last one either, and the paths'
// time offset is measured again (it is a number of samples, so it depends on the rate).
void Radio::new_front_end(const Bank &b) {
  // A Fusion startup failure may keep a legacy single decoder only when it is still configured
  // for this exact input. Preserve the state its callback captured before publishing new state.
  const auto previous_quality_stats =
      std::atomic_load_explicit(&_static_noise_stats, std::memory_order_acquire);
  const LineSinkIdentity previous_line_identity = _line_identity;

  // Recovery must not be able to throw back into the DSP worker. In particular, assigning the
  // diagnostic string may allocate while handling std::bad_alloc; failure to report the reason
  // is preferable to terminating the receiver thread.
  const auto recover_topology_failure = [&](const char *reason, bool fusion_failure,
                                             bool discard_frontend) noexcept {
    try {
      if (_fusion_context) _fusion_context->deactivate();
      _fusion_context.reset();
      _fe_b.reset();
      _line_identity_b = {};
      if (discard_frontend) _fe.reset();

      if (fusion_failure) {
        _fusion_init_failed.store(true, std::memory_order_release);
        _bank_diversity = Diversity::Best;
        _combiner.reset(b.fs, true);
        std::lock_guard<std::mutex> status_lock(_m);
        _comb_status.mode = Diversity::Best;
        _fusion_status = FusionStatus{};
        _fusion_status.error = reason ? reason : "unknown exception";
      }
    } catch (...) {
      // This is a last-resort boundary: no recovery operation may escape this helper.
    }
  };

  try {
    DecoderOpts o;
    _helps.fill(o);
    // Publish a fresh accumulator before constructing the decoder callback. A callback queued by
    // an older front end can only update the accumulator it captured, never this generation's stats.
    auto quality_stats = std::make_shared<StaticNoiseStats>();
    std::atomic_store_explicit(&_static_noise_stats, quality_stats, std::memory_order_release);
    if (++_decoder_instance_generation == 0) ++_decoder_instance_generation;
    _line_identity = {static_cast<uint64_t>(b.gen), _decoder_instance_generation, true};

    const bool had_fusion_topology = static_cast<bool>(_fe_b);
    bool use_fusion = fusion_paths();
    bool fusion_start_failed = false;
    if (use_fusion) {
      // Retire the previous watch before replacing its context; queued work may still hold it.
      if (_fusion_context) _fusion_context->deactivate();
      // The A/B antenna lanes share one RF tune but are decoded independently. Each FrontEnd owns
      // its own sync/flywheel/decoder; only completed RGB rows cross into the fusion queues.
      try {
        auto context = std::make_shared<FusionDecodeContext>(_gate.sink());
        context->runtime.set_diagnostics_enabled(_diagnostic_active.load(std::memory_order_acquire));
        const FrameSink unused_frames = [](const Frame &) {};
        auto next_fe_a = std::make_shared<FrontEnd>(b.fs, b.shift_hz, unused_frames, o, _picture.load(),
          [this, quality_stats, context](const CompletedLine &line) {
            const bool capture = _line_capture_enabled.load(std::memory_order_acquire) &&
                                 static_cast<bool>(_line_sink) && !fusion_paths();
            const int64_t callback_ns = capture ? steady_now_ns() : 0;
            const bool time_line = _diagnostic_active.load(std::memory_order_acquire);
            if (time_line) _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
            if (time_line && _diagnostic_active.load(std::memory_order_acquire)) {
              const auto stage_start = std::chrono::steady_clock::now();
              observe_video_line(line, quality_stats);
              const int64_t line_ns = steady_now_ns();
              context->decoded_rows_a.fetch_add(1, std::memory_order_relaxed);
              context->last_line_a_ns.store(line_ns, std::memory_order_relaxed);
              const double arrival = static_cast<double>(line_ns) * 1e-9;
              if (context->runtime.push_a(line, arrival)) {
                context->queued_rows_a.fetch_add(1, std::memory_order_relaxed);
                kick_fusion_worker();
              }
              if (capture) {
                CompletedLine traced = line;
                traced.pipeline_timing.line_callback_ns = callback_ns;
                _line_sink(traced);
              }
              const uint64_t elapsed_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                  std::chrono::steady_clock::now() - stage_start).count());
              _diagnostic_decoder_line_a.record(elapsed_ns, diagnostic_cpu_core());
            } else {
              observe_video_line(line, quality_stats);
              const int64_t line_ns = steady_now_ns();
              context->decoded_rows_a.fetch_add(1, std::memory_order_relaxed);
              context->last_line_a_ns.store(line_ns, std::memory_order_relaxed);
              const double arrival = static_cast<double>(line_ns) * 1e-9;
              if (context->runtime.push_a(line, arrival)) {
                context->queued_rows_a.fetch_add(1, std::memory_order_relaxed);
                kick_fusion_worker();
              }
              if (capture) {
                CompletedLine traced = line;
                traced.pipeline_timing.line_callback_ns = callback_ns;
                _line_sink(traced);
              }
            }
            if (time_line) _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
          }, _line_identity);

        if (++_decoder_instance_generation == 0) ++_decoder_instance_generation;
        const LineSinkIdentity next_identity_b{static_cast<uint64_t>(b.gen), _decoder_instance_generation, true};
        auto next_fe_b = std::make_shared<FrontEnd>(b.fs, b.shift_hz, unused_frames, o, _picture.load(),
          [this, context](const CompletedLine &line) {
            const bool time_line = _diagnostic_active.load(std::memory_order_acquire);
            if (time_line) _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
            if (time_line && _diagnostic_active.load(std::memory_order_acquire)) {
              const auto stage_start = std::chrono::steady_clock::now();
              const int64_t line_ns = steady_now_ns();
              context->decoded_rows_b.fetch_add(1, std::memory_order_relaxed);
              context->last_line_b_ns.store(line_ns, std::memory_order_relaxed);
              const double arrival = static_cast<double>(line_ns) * 1e-9;
              if (context->runtime.push_b(line, arrival)) {
                context->queued_rows_b.fetch_add(1, std::memory_order_relaxed);
                kick_fusion_worker();
              }
              const uint64_t elapsed_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                  std::chrono::steady_clock::now() - stage_start).count());
              _diagnostic_decoder_line_b.record(elapsed_ns, diagnostic_cpu_core());
            } else {
              const int64_t line_ns = steady_now_ns();
              context->decoded_rows_b.fetch_add(1, std::memory_order_relaxed);
              context->last_line_b_ns.store(line_ns, std::memory_order_relaxed);
              const double arrival = static_cast<double>(line_ns) * 1e-9;
              if (context->runtime.push_b(line, arrival)) {
                context->queued_rows_b.fetch_add(1, std::memory_order_relaxed);
                kick_fusion_worker();
              }
            }
            if (time_line) _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
          }, next_identity_b);

        _line_identity_b = next_identity_b;
        _fusion_context = std::move(context);
        _fe = std::move(next_fe_a);
        _fe_b = std::move(next_fe_b);
        {
          std::lock_guard<std::mutex> status_lock(_m);
          _fusion_status.error.clear();
        }
      } catch (const std::bad_alloc &) {
        fusion_start_failed = true;
        use_fusion = false;
        const bool retain_legacy_frontend =
            !had_fusion_topology && _fe && _fe_fs == b.fs && _fe_shift == b.shift_hz;
        recover_topology_failure("bad_alloc", true, !retain_legacy_frontend);
        if (retain_legacy_frontend) {
          std::atomic_store_explicit(&_static_noise_stats, previous_quality_stats, std::memory_order_release);
          _line_identity = previous_line_identity;
        }
        KP_LOGE("radio: Fusion startup allocation failed; using explicit Best fallback");
      } catch (const std::exception &error) {
        fusion_start_failed = true;
        use_fusion = false;
        const bool retain_legacy_frontend =
            !had_fusion_topology && _fe && _fe_fs == b.fs && _fe_shift == b.shift_hz;
        recover_topology_failure(error.what(), true, !retain_legacy_frontend);
        if (retain_legacy_frontend) {
          std::atomic_store_explicit(&_static_noise_stats, previous_quality_stats, std::memory_order_release);
          _line_identity = previous_line_identity;
        }
        KP_LOGE("radio: Fusion startup failed; using explicit Best fallback: %s", error.what());
      } catch (...) {
        fusion_start_failed = true;
        use_fusion = false;
        const bool retain_legacy_frontend =
            !had_fusion_topology && _fe && _fe_fs == b.fs && _fe_shift == b.shift_hz;
        recover_topology_failure("unknown exception", true, !retain_legacy_frontend);
        if (retain_legacy_frontend) {
          std::atomic_store_explicit(&_static_noise_stats, previous_quality_stats, std::memory_order_release);
          _line_identity = previous_line_identity;
        }
        KP_LOGE("radio: Fusion startup failed with an unknown exception; using explicit Best fallback");
      }
    }

    if (!use_fusion) {
      if (!fusion_start_failed) {
        if (_fusion_context) _fusion_context->deactivate();
        _fusion_context.reset();
        _fe_b.reset();
        _line_identity_b = {};
      }

      // If the previous legacy decoder is still valid, Fusion recovery retained it and restored
      // the stats/identity it captured. Otherwise construct a fresh single-decoder fallback.
      if (!fusion_start_failed || !_fe) {
        try {
          _fe = std::make_shared<FrontEnd>(b.fs, b.shift_hz, _gate.sink(), o, _picture.load(),
            [this, quality_stats](const CompletedLine &line) {
              const bool capture = _line_capture_enabled.load(std::memory_order_acquire) &&
                                   static_cast<bool>(_line_sink);
              const int64_t callback_ns = capture ? steady_now_ns() : 0;
              observe_video_line(line, quality_stats);
              if (capture) {
                CompletedLine traced = line;
                traced.pipeline_timing.line_callback_ns = callback_ns;
                _line_sink(traced);
              }
            }, _line_identity);
        } catch (const std::exception &error) {
          _fe.reset();
          KP_LOGE("radio: single-decoder construction failed: %s", error.what());
          if (fusion_start_failed) {
            try {
              std::lock_guard<std::mutex> status_lock(_m);
              _fusion_status.error = std::string("Fusion fallback failed: ") + error.what();
            } catch (...) {
              // Preserve the original Fusion startup error if reporting this secondary failure allocates.
            }
          }
        } catch (...) {
          _fe.reset();
          KP_LOGE("radio: single-decoder construction failed with an unknown exception");
          if (fusion_start_failed) {
            try {
              std::lock_guard<std::mutex> status_lock(_m);
              _fusion_status.error = "Fusion fallback failed: unknown exception";
            } catch (...) {
              // Preserve the original Fusion startup error if reporting this secondary failure allocates.
            }
          }
        }
      }
    }

    // Never mark an old decoder as current after construction failed. handle_watch() will retry
    // on the next bank because it checks !_fe before using decoder state.
    if (!_fe) return;
    _fe_fs = b.fs;
    _fe_shift = b.shift_hz;
    _combiner.reset(b.fs);
    _repair.new_stream();
  } catch (const std::bad_alloc &) {
    const bool fusion_requested = fusion_paths() ||
        _diversity.load(std::memory_order_acquire) == Diversity::Fusion;
    recover_topology_failure("bad_alloc", fusion_requested, true);
    KP_LOGE("radio: decoder topology allocation failed (bad_alloc); receiver worker kept alive");
  } catch (const std::exception &error) {
    const bool fusion_requested = fusion_paths() ||
        _diversity.load(std::memory_order_acquire) == Diversity::Fusion;
    recover_topology_failure(error.what(), fusion_requested, true);
    KP_LOGE("radio: decoder topology construction failed; receiver worker kept alive: %s", error.what());
  } catch (...) {
    const bool fusion_requested = fusion_paths() ||
        _diversity.load(std::memory_order_acquire) == Diversity::Fusion;
    recover_topology_failure("unknown exception", fusion_requested, true);
    KP_LOGE("radio: decoder topology construction failed with unknown exception; receiver worker kept alive");
  }
}
void Radio::observe_video_line(const CompletedLine &line, const std::shared_ptr<StaticNoiseStats> &stats) {
  if (!line.pixels || line.width < 3 || !line.samples_valid || !line.hsync_locked || line.holdover) return;
  const float noise = decoded_line_static_noise(std::span<const uint32_t>(line.pixels,
                                                                          static_cast<std::size_t>(line.width)));
  stats->sum.fetch_add(static_cast<double>(noise), std::memory_order_relaxed);
  stats->lines.fetch_add(1, std::memory_order_relaxed);
}

// The stream restarted with the same settings: the decoder is kept, and re-phases onto the new stream within a
// few lines (HDZero's locks again within a frame). True: one restart too many for 40 MS/s (FallbackPolicy; never in
// an HDZero watch).
bool Radio::stream_restarted(const Bank &b, int64_t t_ms) {
  std::string why;
  if (_rx) why = _rx->status().last_fault;
  KP_LOGW("radio: stream restarted (gen %u, %s), decoder keeps going", b.gen, why.c_str());
  return _fb.stream_restarted(t_ms, b.fs);
}

// The receiver's count of the blocks its stream gave up on, read every FallbackPolicy::kPollMs with the busier
// processing thread's load. True: too many lately for 40 MS/s (never in an HDZero watch: it does not fall back).
bool Radio::blocks_lost(const Bank &b, int64_t t_ms) {
  if (!_rx || !_fb.poll_due(t_ms)) return false;
  double load;
  {
    std::lock_guard<std::mutex> l(_m);
    // the DSP thread, or the decoding after it: the analog decode thread, or an HDZero watch's busiest thread
    load = std::max(_load, _hdz ? _hdz->load() : _dload);
  }
  return _fb.blocks_lost(t_ms, b.fs, _rx->status().mid_drops, load);
}

// The watch does not hold up at 40 MS/s (FallbackPolicy has it at 20 MS/s from here on): the bank in hand is
// from the old stream, the next ones come at 20 MS/s to a new decoder.
void Radio::fall_back(double hz) {
  _fe.reset();
  _fe_b.reset();
  if (_fusion_context) _fusion_context->deactivate();
  _fusion_context.reset();
  _watch_gen = ~0u;
  tune(hz, 2, true);  // as a watch: off-centre tuning picks the centre for 20 MS/s
}

// The gain Blind spot repair is told for a bank: the one it was taken at, or with no stamp to go by (the chip's own
// gain control) the one asked.
double Radio::repair_gain(double at_db) const { return at_db >= 0 ? at_db : _gain.asked_db(); }

// The watched stream read for its level (GainControl): what was looked through of the bank's path A, and of its
// path B when both antennas are in use (they share the gain; null: A alone), at the gain the bank was taken at (< 0:
// not known).
void Radio::watch_gain(const Bank &b, const GainControl::Looked &a, const GainControl::Looked *lb, double at_db,
                       int64_t t_ms) {
  _gain.stream_is(b.fs, b.shift_hz);
  if (!_gain.watch(a, lb, at_db, t_ms)) return;
  const double before = _gain.asked_db();
  const double db = write_watch_gain();
  if (_gain.held())
    KP_LOGI("radio: gain to %.0f dB, held there: %.0f MS/s with the carrier %.1f MHz off the stream's centre", db,
            b.fs / 1e6, b.shift_hz / 1e6);
  else
    KP_LOGI("radio: gain to %.0f dB: the stream %s (size %.0f counts)", db,
            db < before ? "is at the receiver's ceiling" : "has room for more", _gain.size());
}

// The app's pick for the watch has changed (GainControl): it goes to the receiver as the gain alone, which it writes
// to the chip while the stream runs (patches/README.md): nothing restarts and no samples are lost, at most the line
// the change falls in shows it. Returns the gain, dB.
double Radio::write_watch_gain() {
  wsdr::RxSettings s = _rx->settings();
  s.gain_db = _gain.for_tune(true).db;
  _rx->set(s);
  return s.gain_db;
}

// The live SNR's spectrum is being taken, or is due: the bank in hand goes into it (measure_snr).
bool Radio::snr_due(int64_t t_ms) const { return _snr_psd || t_ms - _snr_t_ms >= kSnrEveryMs; }

void Radio::measure_snr(const std::vector<cf> &iq, double fs, double shift_hz, int64_t t_ms) {
  if (!snr_due(t_ms)) return;
  if (!_snr_psd) {
    _snr_psd = std::make_unique<Psd>(1024);
    _snr_have = 0;
    _snr_need = static_cast<size_t>(kPsdSpan * fs);
  }
  _snr_psd->add(iq.data(), iq.size());
  _snr_have += iq.size();
  if (_snr_have < _snr_need) return;
  // Around the carrier (at shift_hz: beside the centre with off-centre tuning), within the band the RX filter
  // passes: the BW40 DFIR's +-ScanPlan::kEdge at 40 MS/s, the BW20 set's +-kSnrSpan at 20 MS/s.
  const double pass = fs >= 40e6 ? ScanPlan::kEdge : std::min(kSnrSpan, 0.4 * fs);
  const float snr = carrier_snr(_snr_psd->db(), fs, std::min(kSnrSpan, 0.4 * fs), shift_hz, pass);
  _snr_psd.reset();
  _snr_t_ms = now_ms();
  std::lock_guard<std::mutex> l(_m);
  _snr_db = snr;
}

// One bank of a watch: both antennas' samples in, a block of discriminator output on to the decode thread.
void Radio::handle_watch(Bank &b) {
  double req;
  int req_rate;
  {
    std::lock_guard<std::mutex> l(_m);
    req = _req_hz;
    req_rate = _req_rate;
  }
  if (!b.tuned_to(req, wsdr::Receiver::rate_of(req_rate))) return;  // (the rate: a fallback's change of it)
  const int64_t t = now_ms();
  // Apply a diversity-mode change before deciding which decoder topology to construct.
  take_diversity(b.fs);
  // the decoder for this stream, and whether 40 MS/s is holding up (a restart now, blocks lost lately)
  bool give_up = false;
  const bool topology_changed = fusion_paths() != static_cast<bool>(_fe_b);
  if (!_fe || topology_changed || b.fs != _fe_fs || b.shift_hz != _fe_shift) new_front_end(b);
  else if (b.gen != _watch_gen) give_up = stream_restarted(b, t);
  if (!_fe) return;  // A decoder allocation failure is reported; never dereference a missing front end.
  if (_fe && _line_identity.valid && _line_identity.input_stream_generation != b.gen)
    _line_identity.input_stream_generation = b.gen;
  if (_fe_b && _line_identity_b.valid && _line_identity_b.input_stream_generation != b.gen)
    _line_identity_b.input_stream_generation = b.gen;
  if (give_up || blocks_lost(b, t)) {
    fall_back(req);
    return;
  }
  // After a restart, or banks lost on the way here, this bank does not follow on from the last one.
  const bool gap = b.gen != _watch_gen || b.seq != _watch_seq + 1;
  _watch_gen = b.gen;
  _watch_seq = b.seq;
  _iqb_fresh = false;
  const double at_db = _stamps.of(b.gain_db, b.gen, _gain.asked_db());  // (< 0: not known)
  const bool repair = _repair.wanted(b.shift_hz);
  if (fusion_paths()) {
    // Do not run Combiner here: its A/B IQ lanes are observations to independent decoders.
    GainControl::Looked looked[2];
    unpack(b, kPathA, _iq, &looked[kPathA]);
    unpack(b, kPathB, _iqb, &looked[kPathB]);
    _iqb_fresh = true;
    watch_gain(b, looked[kPathA], &looked[kPathB], at_db, t);
    measure_snr(_iq, b.fs, b.shift_hz, t);
    record_bank(b);
    _repair.bank({b.fs, b.shift_hz, repair_gain(at_db)}, repair, t, _iq, &_iqb);
    demod_for_fusion_decoders(gap, b);
    return;
  }
  if (gap) _combiner.cut();  // (it must not delay a path with samples from before the hole)
  // The stream for the discriminator, into _iq. What reads a path as it came in, or changes it ahead of the
  // combiner, has the paths laid out whole first: the live SNR's spectrum while one is being taken, a recording,
  // the repair. The rest of the time the combiner takes both paths from the bank's words itself.
  if (both_paths() && !repair && !snr_due(t) && !_rec.wanted())
    watch_from_words(b, at_db, t);
  else
    watch_laid_out(b, at_db, repair, t);
  note_combiner(b.fs, t);
  demod_for_decoder(gap, b);
}

// A watched bank with its paths laid out whole: path A in _iq, path B in _iqb where both antennas are in use, read
// and changed there by what wants them so, and then combined: path B lined up and turned into step with A, and both
// weighted by their SNR (Combine) or the cleaner of the two taken (Best), in place of A in _iq. at_db: the gain the
// bank was taken at (StampedGain; < 0: not known). repair: Blind spot repair is at work on this bank.
void Radio::watch_laid_out(const Bank &b, double at_db, bool repair, int64_t t_ms) {
  GainControl::Looked looked[2];
  unpack(b, kPathA, _iq, &looked[kPathA]);
  const bool both = both_paths();
  if (both) {
    unpack(b, kPathB, _iqb, &looked[kPathB]);
    _iqb_fresh = true;
  }
  watch_gain(b, looked[kPathA], both ? &looked[kPathB] : nullptr, at_db, t_ms);
  measure_snr(_iq, b.fs, b.shift_hz, t_ms);  // path A, as without combining
  record_bank(b);
  // the chip's DC filter undone on each path in use, ahead of the combiner, at the gain the bank was taken at
  _repair.bank({b.fs, b.shift_hz, repair_gain(at_db)}, repair, t_ms, _iq, both ? &_iqb : nullptr);
  if (both) _combiner.process(_iq.data(), _iqb.data(), std::min(_iq.size(), _iqb.size()));
}

// A watched bank of both antennas where nothing wants its paths laid out: the combiner has each block of them from
// the bank's words as it gets to it (BankPaths), and makes the same stream of them in _iq, to the bit. Laid out
// first, a 40 MS/s bank's two paths are 128 KiB of floats that go out to the next cache and come back for the
// combiner, and Best has seven eighths of the path it does not use unpacked for nothing. MEASURED on an LG G7 at
// 40 MS/s, the DSP thread's share of its time at work: Combine 0.745 -> 0.731, Best 0.604 -> 0.587.
void Radio::watch_from_words(const Bank &b, double at_db, int64_t t_ms) {
  const size_t ns = b.data.size() / 8;
  _iq.resize(ns);
  BankPaths paths(b.data.data(), ns);
  _combiner.process(paths, _iq.data(), ns);
  const GainControl::Looked &a = paths.looked(kPathA);
  watch_gain(b, a, &paths.looked(kPathB), at_db, t_ms);
  // (the repair is not at work: its stages are only told the gain)
  _repair.bank({b.fs, b.shift_hz, repair_gain(at_db)}, false, t_ms, _iq, nullptr);
}

// The Diversity setting, taken once for the whole bank: path B's gain watch, its repair and the combiner all go
// by the same. A change starts the combiner afresh.
void Radio::take_diversity(double fs) {
  const Diversity requested = _diversity.load();
  const unsigned reported_processors = std::thread::hardware_concurrency();
  // Unknown capacity must use the conservative single-core policy, not silently enable Fusion.
  const unsigned processors = reported_processors == 0 ? 1 : reported_processors;
  Diversity d = requested;
  if (d == Diversity::Fusion && _fusion_init_failed.load(std::memory_order_acquire))
    d = Diversity::Best;
  // Leave the DSP/USB path headroom: two cores support only one decoded lane,
  // three support the legacy pre-demodulator combiner, and four are the minimum
  // for two decoders plus the independent fusion worker.
  if (processors <= 2 && d == Diversity::Combine) d = Diversity::Best;
  if (processors <= 2 && d == Diversity::Fusion) d = Diversity::Best;
  else if (processors == 3 && d == Diversity::Fusion) d = Diversity::Combine;
  if (d == Diversity::Fusion && _paths < 2) d = Diversity::Off;
  if (d != requested)
    KP_LOGW("radio: diversity %s reduced to %s for %u logical processors%s",
            diversity_name(requested), diversity_name(d), processors,
            _paths < 2 ? " (adapter has one antenna path)" : "");
  if (d == _bank_diversity) return;
  _bank_diversity = d;
  update_fusion_audio_source(0);
  _combiner.reset(fs, d == Diversity::Best);
  {
    std::lock_guard<std::mutex> l(_m);
    _comb_status.mode = d;
    _comb_status.s = Combiner::Stats{};
    _fusion_status = FusionStatus{};
    _fusion_status.active = d == Diversity::Fusion;
  }
  KP_LOGI("radio: video antennas %s", d == Diversity::Combine ? "A + B combined"
                                      : d == Diversity::Best  ? "the cleaner of A and B"
                                      : d == Diversity::Fusion ? "A/B independently decoded (same-frequency fusion)"
                                                              : "A only");
}

// Once a second: the combiner's numbers for the status.
void Radio::note_combiner(double fs, int64_t t_ms) {
  if (t_ms - _comb_t0_ms < 1000) return;
  _comb_t0_ms = t_ms;
  const bool comb = both_paths();
  ComboStatus cs;
  cs.mode = _bank_diversity;
  if (comb) cs.s = _combiner.take_stats();
  bool news;
  {
    std::lock_guard<std::mutex> l(_m);
    news = comb && (_comb_status.mode == Diversity::Off || cs.s.lag != _comb_status.s.lag ||
                    cs.s.lag_measured != _comb_status.s.lag_measured);
    _comb_status = cs;
  }
  if (news)
    KP_LOGI("radio: antenna B taken as %d samples (%.0f ns) ahead of A, %s", cs.s.lag, cs.s.lag / fs * 1e9,
            cs.s.lag_measured ? "measured" : "none until measured");
}

// _iq through the discriminator (this thread's half of the work), then on to the decode thread. gap: the frames
// around this block are torn (FrameGate). t_sampled: when its last sample was taken.
void Radio::update_fusion_audio_source(int source) noexcept {
  const int selected = source == 0 ? 0 : 1;
  const int previous = _fusion_audio_source.exchange(selected, std::memory_order_acq_rel);
  if (previous != selected) {
    _audio_source_epoch.fetch_add(1, std::memory_order_acq_rel);
    kick_audio_worker();
  }
}

void Radio::kick_audio_worker() noexcept {
  if (!_audio_wakeup_pending.exchange(true, std::memory_order_acq_rel))
    _audio_wakeup.release();
}

void Radio::process_audio(const std::vector<float> &discriminator, int source,
                          uint64_t audio_epoch, uint64_t source_epoch) {
  if (!_audio_enabled.load(std::memory_order_acquire) ||
      _audio_epoch.load(std::memory_order_acquire) != audio_epoch ||
      _audio_source_epoch.load(std::memory_order_acquire) != source_epoch) return;
  const double subcarrier_hz = _audio_subcarrier_hz.load(std::memory_order_acquire);
  if (audio_epoch != _audio_seen_epoch) {
    _audio_demod.reset(subcarrier_hz);
    _audio_demod.set_deviation_hz(_audio_deviation_hz.load(std::memory_order_acquire));
    _audio_demod.set_deemphasis_us(_audio_deemphasis_us.load(std::memory_order_acquire));
    _audio_seen_epoch = audio_epoch;
    _audio_seen_source_epoch = ~0ull;
    _audio_last_source = -1;
    _audio_last_pcm = 0;
  }
  const bool source_changed = source != _audio_last_source || source_epoch != _audio_seen_source_epoch;
  if (source_changed) {
    // The fade is tagged with the new source generation; queued PCM from the old source is discarded.
    if (_audio_last_source >= 0 && _audio_last_pcm != 0) {
      std::array<int16_t, 240> fade{};
      for (std::size_t i = 0; i < fade.size(); ++i)
        fade[i] = static_cast<int16_t>(static_cast<int32_t>(_audio_last_pcm) *
                                      static_cast<int32_t>(fade.size() - i - 1) /
                                      static_cast<int32_t>(fade.size()));
      _audio_pcm.push(fade, audio_epoch, source_epoch);
    }
    _audio_demod.reset(subcarrier_hz);
    _audio_demod.set_deviation_hz(_audio_deviation_hz.load(std::memory_order_acquire));
    _audio_demod.set_deemphasis_us(_audio_deemphasis_us.load(std::memory_order_acquire));
    _audio_seen_source_epoch = source_epoch;
    _audio_last_source = source;
    _audio_last_pcm = 0;
  }
  std::array<int16_t, 256> pcm{};
  const std::size_t count = _audio_demod.process(discriminator, pcm);
  _audio_pcm.push(std::span<const int16_t>(pcm.data(), count), audio_epoch, source_epoch);
  if (count != 0) _audio_last_pcm = pcm[count - 1];
}

void Radio::audio_loop() {
  // Optional audio DSP stays at the normal thread priority so it yields to video and Fusion workers.
  AudioDemodBlock block;
  double busy_seconds = 0.0;
  int64_t load_window_start_ms = now_ms();
  while (!_stop) {
    _audio_wakeup.acquire();
    _audio_wakeup_pending.store(false, std::memory_order_release);
    if (_stop) break;
    const auto work_start = std::chrono::steady_clock::now();
    for (int path = 0; path < 2; ++path) {
      auto &input = path == 0 ? _audio_blocks_a : _audio_blocks_b;
      auto &pool = path == 0 ? _decq : _decq_b;
      for (std::size_t drained = 0; drained < AudioDemodBlockQueue::kCapacity && input.pop(block); ++drained) {
        const uint64_t audio_epoch = _audio_epoch.load(std::memory_order_acquire);
        const uint64_t source_epoch = _audio_source_epoch.load(std::memory_order_acquire);
        const int selected_source = _fusion_audio_source.load(std::memory_order_acquire);
        if (_audio_enabled.load(std::memory_order_acquire) &&
            block.audio_epoch == audio_epoch && block.source_epoch == source_epoch &&
            block.source == selected_source && block.source == path) {
          process_audio(block.samples, block.source, block.audio_epoch, block.source_epoch);
        }
        pool.recycle(std::move(block.samples));
      }
    }
    busy_seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - work_start).count();
    const int64_t now = now_ms();
    if (now - load_window_start_ms >= 1000) {
      _audio_load.store(busy_seconds / ((now - load_window_start_ms) / 1000.0),
                        std::memory_order_relaxed);
      busy_seconds = 0.0;
      load_window_start_ms = now;
    }
  }
}

void Radio::demod_for_decoder(bool gap, const Bank &bank) {
  DemodBlock blk = _decq.blank();
  blk.fe = _fe;
  blk.line_identity = _line_identity;
  blk.gap = gap;
  blk.t_sampled = bank.t_sampled;
  blk.pipeline_timing = bank.pipeline_timing;
  if (blk.pipeline_timing.bank_callback_ns) blk.pipeline_timing.demod_start_ns = steady_now_ns();
  _fe->set_picture(_picture.load(std::memory_order_relaxed));  // whatever set_picture() last said, block by block
  _fe->set_audio_subcarrier(_audio_subcarrier_hz.load(std::memory_order_acquire),
                            _audio_enabled.load(std::memory_order_acquire));
  _fe->demod(_iq.data(), _iq.size(), blk.d);
  if (blk.pipeline_timing.bank_callback_ns) blk.pipeline_timing.demod_complete_ns = steady_now_ns();
  _decq.push(std::move(blk), [this](const DemodBlock &) {
    if (_diagnostic_active.load(std::memory_order_acquire)) {
      _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
      if (_diagnostic_active.load(std::memory_order_acquire)) {
        _diagnostic_decode_dropped_a.fetch_add(1, std::memory_order_relaxed);
        _diagnostic_last_decode_drop_a_ns.store(diagnostic_now_ns(), std::memory_order_relaxed);
      }
      _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
    }
  });
  if (_diagnostic_active.load(std::memory_order_acquire)) {
    _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
    if (_diagnostic_active.load(std::memory_order_acquire)) _diagnostic_decode_queue.observe(_decq.size());
    _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
  }
}

// Both independent decoder instances consume the same bank interval, but never share demodulator or PLL state.
void Radio::demod_for_fusion_decoders(bool gap, const Bank &bank) {
  if (!_fe || !_fe_b || !_fusion_context) return;
  const PictureOpts picture = _picture.load(std::memory_order_relaxed);
  DemodBlock a = _decq.blank();
  a.fe = _fe;
  a.line_identity = _line_identity;
  a.fusion_context = _fusion_context;
  a.fusion_path = 0;
  a.gap = gap;
  a.t_sampled = bank.t_sampled;
  a.pipeline_timing = bank.pipeline_timing;
  if (a.pipeline_timing.bank_callback_ns) a.pipeline_timing.demod_start_ns = steady_now_ns();
  _fe->set_picture(picture);
  _fe->set_audio_subcarrier(_audio_subcarrier_hz.load(std::memory_order_acquire),
                            _audio_enabled.load(std::memory_order_acquire));
  _fe_b->set_audio_subcarrier(_audio_subcarrier_hz.load(std::memory_order_acquire),
                              _audio_enabled.load(std::memory_order_acquire));
  _fe->demod(_iq.data(), _iq.size(), a.d);
  if (a.pipeline_timing.bank_callback_ns) a.pipeline_timing.demod_complete_ns = steady_now_ns();
  _decq.push(std::move(a), [this](const DemodBlock &) {
    if (_diagnostic_active.load(std::memory_order_acquire)) {
      _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
      if (_diagnostic_active.load(std::memory_order_acquire)) {
        _diagnostic_decode_dropped_a.fetch_add(1, std::memory_order_relaxed);
        _diagnostic_last_decode_drop_a_ns.store(diagnostic_now_ns(), std::memory_order_relaxed);
      }
      _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
    }
  });
  if (_diagnostic_active.load(std::memory_order_acquire)) {
    _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
    if (_diagnostic_active.load(std::memory_order_acquire)) _diagnostic_decode_queue.observe(_decq.size());
    _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
  }

  DemodBlock b = _decq.blank();
  b.fe = _fe_b;
  b.line_identity = _line_identity_b;
  b.fusion_context = _fusion_context;
  b.fusion_path = 1;
  b.gap = gap;
  b.t_sampled = bank.t_sampled;
  b.pipeline_timing = bank.pipeline_timing;
  if (b.pipeline_timing.bank_callback_ns) b.pipeline_timing.demod_start_ns = steady_now_ns();
  _fe_b->set_picture(picture);
  _fe_b->demod(_iqb.data(), _iqb.size(), b.d);
  if (b.pipeline_timing.bank_callback_ns) b.pipeline_timing.demod_complete_ns = steady_now_ns();
  _decq_b.push(std::move(b), [this](const DemodBlock &) {
    if (_diagnostic_active.load(std::memory_order_acquire)) {
      _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
      if (_diagnostic_active.load(std::memory_order_acquire)) {
        _diagnostic_decode_dropped_b.fetch_add(1, std::memory_order_relaxed);
        _diagnostic_last_decode_drop_b_ns.store(diagnostic_now_ns(), std::memory_order_relaxed);
      }
      _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
    }
  });
  if (_diagnostic_active.load(std::memory_order_acquire)) {
    _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
    if (_diagnostic_active.load(std::memory_order_acquire)) _diagnostic_decode_queue.observe(_decq_b.size());
    _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
  }
}

void Radio::decode_loop(unsigned path) {
  const bool antenna_b = path == 1;
  boost_thread(antenna_b ? "decode-b" : "decode-a");
  CoreKeeper cores(antenna_b ? "decode-b" : "decode-a", _fast_cores);
  DecodeQueue &queue = antenna_b ? _decq_b : _decq;
  std::shared_ptr<FrontEnd> current;
  LineSinkIdentity current_identity{};
  std::shared_ptr<FusionDecodeContext> current_fusion;
  double busy = 0;
  int64_t t0 = now_ms();
  auto publish_load = [&](int64_t now) {
    if (now - t0 < 1000) return;
    if (cores.look()) _cores_back++;
    _worker_load[path].store(busy / ((now - t0) / 1000.0), std::memory_order_relaxed);
    {
      std::lock_guard<std::mutex> l(_m);
      // FallbackPolicy's busy threshold is defined for the busiest processing thread,
      // not total core-equivalent utilization across parallel workers.
      _dload = std::max({_worker_load[0].load(std::memory_order_relaxed),
                         _worker_load[1].load(std::memory_order_relaxed),
                         _worker_load[2].load(std::memory_order_relaxed)});
    }
    busy = 0;
    t0 = now;
  };
  while (!_stop) {
    DemodBlock blk;
    if (!queue.pop(blk, 200, _stop)) {
      // An idle lane must publish zero load too; otherwise its last busy sample stays in
      // _dload after leaving Fusion and can spuriously trigger the stream fallback policy.
      publish_load(now_ms());
      continue;
    }
    if (blk.pipeline_timing.bank_callback_ns) blk.pipeline_timing.decode_dequeue_ns = steady_now_ns();
    const auto ta = std::chrono::steady_clock::now();
    if (_diagnostic_active.load(std::memory_order_acquire)) {
      _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
      if (_diagnostic_active.load(std::memory_order_acquire)) _diagnostic_decode_queue.observe(queue.size());
      _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
    }
    if (blk.fe != current) {
      current = blk.fe;
      current_identity = {};
      if (!antenna_b) {
        _frames_at_last = 0;
        _fps_t0_ms = now_ms();
        std::lock_guard<std::mutex> l(_m);
        _vstats = DecoderStats{};
        _fps = 0;
      }
    }
    if (blk.line_identity.valid &&
        (!current_identity.valid ||
         blk.line_identity.input_stream_generation != current_identity.input_stream_generation ||
         blk.line_identity.decoder_instance_generation != current_identity.decoder_instance_generation)) {
      current->set_line_sink_identity(blk.line_identity);
      current_identity = blk.line_identity;
    }
    if (blk.gap && !blk.fusion_context) _gate.gap(now_ms());
    const bool time_decoder = _diagnostic_active.load(std::memory_order_acquire);
    if (time_decoder) _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
    if (time_decoder && _diagnostic_active.load(std::memory_order_acquire)) {
      const auto stage_start = std::chrono::steady_clock::now();
      if (blk.pipeline_timing.bank_callback_ns) blk.pipeline_timing.decode_start_ns = steady_now_ns();
      current->decode(blk.d, blk.t_sampled, blk.pipeline_timing);
      const uint64_t elapsed_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now() - stage_start).count());
      (antenna_b ? _diagnostic_decoder_b : _diagnostic_decoder_a).record(elapsed_ns, diagnostic_cpu_core());
    } else {
      if (blk.pipeline_timing.bank_callback_ns) blk.pipeline_timing.decode_start_ns = steady_now_ns();
      current->decode(blk.d, blk.t_sampled, blk.pipeline_timing);
    }
    if (time_decoder) _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
    if (blk.fusion_context && blk.fusion_context->active.load(std::memory_order_acquire)) {
      // A and B callbacks feed separate SPSC row queues. Wake the fusion worker
      // after either decoder finishes so a late A row is processed immediately;
      // waking only from B can leave a newly completed A row waiting for the
      // next B block and can expire the pair-wait window prematurely.
      if (!antenna_b) current_fusion = blk.fusion_context;
      _fusionq.push_merging(
          FusionWork{blk.fusion_context, blk.gap},
          [](FusionWork &pending, FusionWork &next) {
            if (pending.context != next.context) return false;
            pending.gap |= next.gap;
            return true;
          },
          [](FusionWork &lost, FusionWork &next) {
            if (lost.context == next.context) next.gap |= lost.gap;
          });
      kick_fusion_worker();
    } else if (!antenna_b && !blk.fusion_context && current_fusion) {
      // The A lane is back on the legacy path. Ask the fusion worker to discard
      // the previous assembler before any subsequent single-source output.
      _fusionq.push_merging(
          FusionWork{nullptr, false},
          [](FusionWork &pending, FusionWork &next) { return !pending.context && !next.context; },
          [](FusionWork &, FusionWork &) {});
      kick_fusion_worker();
      current_fusion.reset();
    }
    bool audio_queued = false;
    if (_audio_enabled.load(std::memory_order_acquire)) {
      // Snapshot the generation before the mode. If a mode change races this block, the
      // second generation check rejects it instead of tagging an old Fusion/legacy block
      // with the new epoch and allowing it to leak into the newly selected audio path.
      const uint64_t audio_epoch = _audio_epoch.load(std::memory_order_acquire);
      const uint64_t source_epoch = _audio_source_epoch.load(std::memory_order_acquire);
      const Diversity diversity = _diversity.load(std::memory_order_acquire);
      const int selected_source = _fusion_audio_source.load(std::memory_order_acquire);
      const bool generation_current =
          audio_epoch == _audio_epoch.load(std::memory_order_acquire) &&
          source_epoch == _audio_source_epoch.load(std::memory_order_acquire);
      if (generation_current && diversity == Diversity::Fusion &&
          blk.fusion_context && blk.fusion_context->active.load(std::memory_order_acquire) &&
          selected_source == static_cast<int>(path)) {
        auto &audio_queue = antenna_b ? _audio_blocks_b : _audio_blocks_a;
        audio_queued = audio_queue.push(blk.d, audio_epoch, source_epoch, static_cast<int>(path));
      } else if (generation_current && diversity != Diversity::Fusion &&
                 !antenna_b && !blk.fusion_context) {
        audio_queued = _audio_blocks_a.push(blk.d, audio_epoch, source_epoch, 0);
      }
    }
    if (audio_queued) kick_audio_worker();
    const int64_t t = now_ms();
    if (!antenna_b && t - _fps_t0_ms >= 1000) {
      const auto stats = current->stats();
      std::lock_guard<std::mutex> l(_m);
      _vstats = stats;
      _fps = static_cast<float>((stats.frames - _frames_at_last) * 1000.0 / (t - _fps_t0_ms));
      _frames_at_last = stats.frames;
      _fps_t0_ms = t;
    }
    if (!audio_queued) queue.recycle(std::move(blk));
    busy += std::chrono::duration<double>(std::chrono::steady_clock::now() - ta).count();
    publish_load(t);
  }
}

void Radio::kick_fusion_worker() noexcept {
  // A semaphore token represents pending work; an atomic flag coalesces the common case. Decoder callbacks do
  // not take the fusion work-queue mutex or perform fusion work themselves.
  if (!_fusion_wakeup_pending.exchange(true, std::memory_order_acq_rel))
    _fusion_wakeup.release();
}

void Radio::fusion_loop() {
  boost_thread("fusion");
  CoreKeeper cores("fusion", _fast_cores);
  std::shared_ptr<FusionDecodeContext> current;
  double busy = 0;
  int64_t t0 = now_ms();
  bool diagnostic_was_active = false;
  int pending_audio_source = -1;
  int64_t pending_audio_source_since_ms = 0;
  auto publish_load = [&](int64_t now) {
    if (now - t0 < 1000) return;
    if (cores.look()) _cores_back++;
    _worker_load[2].store(busy / ((now - t0) / 1000.0), std::memory_order_relaxed);
    {
      std::lock_guard<std::mutex> l(_m);
      // FallbackPolicy's busy threshold is defined for the busiest processing thread,
      // not total core-equivalent utilization across parallel workers.
      _dload = std::max({_worker_load[0].load(std::memory_order_relaxed),
                         _worker_load[1].load(std::memory_order_relaxed),
                         _worker_load[2].load(std::memory_order_relaxed)});
    }
    busy = 0;
    t0 = now;
  };
  while (!_stop) {
    const bool diagnostic_active_now = _diagnostic_active.load(std::memory_order_acquire);
    if (diagnostic_active_now && !diagnostic_was_active) {
      _gate.reset_diagnostics();
      _gate.set_diagnostics_enabled(true);
      if (current) {
        current->runtime.reset_diagnostics();
        current->assembler.reset_diagnostics();
      }
    } else if (!diagnostic_active_now && diagnostic_was_active) {
      _gate.set_diagnostics_enabled(false);
      if (current) {
        current->runtime.set_diagnostics_enabled(false);
        current->assembler.set_diagnostics_enabled(false);
      }
    }
    diagnostic_was_active = diagnostic_active_now;
    // Row callbacks signal this coalesced semaphore without taking the ThreadQueue mutex.
    // The short timed wait also bounds single-source fallback deadline overshoot and lets
    // shutdown make progress even when no further decoder rows arrive.
    _fusion_wakeup.try_acquire_for(current && current->active.load(std::memory_order_acquire)
        ? std::chrono::milliseconds(2) : std::chrono::milliseconds(200));
    _fusion_wakeup_pending.store(false, std::memory_order_release);

    FusionWork work;
    bool work_gap = false;
    while (_fusionq.pop(work, 0, _stop)) {
      const bool context_changed = work.context != current;
      if (context_changed) {
        pending_audio_source = -1;
        _fusion_worker_budget_exhaustions = 0;
        if (current) current->assembler.reset();
        current = work.context;
        if (current) {
          const bool capture_active = _diagnostic_active.load(std::memory_order_acquire);
          current->runtime.set_diagnostics_enabled(capture_active);
          current->assembler.set_diagnostics_enabled(capture_active);
        }
      }
      // A discontinuity is scoped to the context that reported it. Do not carry
      // an old generation's gap across a later context transition in this batch.
      work_gap = fusion_work_gap_after_item(work_gap, context_changed, work.gap);
    }
    // Process the current runtime even on a timeout: a lone row becomes eligible for
    // deterministic fallback after max_pair_wait_seconds without needing another block.
    const auto ta = std::chrono::steady_clock::now();
    if (current && current->active.load(std::memory_order_acquire)) {
      if (work_gap) _gate.gap(now_ms());
      current->assembler.set_diagnostics_enabled(_diagnostic_active.load(std::memory_order_acquire));
      int rows = 0;
      for (; rows < kFusionWorkerDrainBudget; ++rows) {
        const double now_s = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        fusion::FusionRuntimeResult result{};
        current->runtime.set_diagnostics_enabled(_diagnostic_active.load(std::memory_order_acquire));
        const bool time_fusion = _diagnostic_active.load(std::memory_order_acquire);
        if (time_fusion) _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
        if (time_fusion && _diagnostic_active.load(std::memory_order_acquire)) {
          const auto stage_start = std::chrono::steady_clock::now();
          result = current->runtime.process(now_s, current->output);
          _diagnostic_fusion_queue_a.observe(current->runtime.queue_depth_a());
          _diagnostic_fusion_queue_b.observe(current->runtime.queue_depth_b());
          const uint64_t elapsed_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::steady_clock::now() - stage_start).count());
          _diagnostic_fusion.record(elapsed_ns, diagnostic_cpu_core());
        } else {
          result = current->runtime.process(now_s, current->output);
        }
        if (time_fusion) _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
        if (result.output == fusion::FusionRuntimeOutput::None) break;
        if (result.output == fusion::FusionRuntimeOutput::SingleA) {
          pending_audio_source = -1;
          update_fusion_audio_source(0);
        } else if (result.output == fusion::FusionRuntimeOutput::SingleB) {
          pending_audio_source = -1;
          update_fusion_audio_source(1);
        } else if (result.output == fusion::FusionRuntimeOutput::Fused) {
          // The one-second rolling pixel totals reflect actual per-region output decisions,
          // including A's unregistered margins. Require a short stable majority before switching.
          const auto contribution = current->runtime.diagnostics();
          const uint64_t a_pixels = contribution.window_a_pixels;
          const uint64_t b_pixels = contribution.window_b_pixels;
          if (a_pixels != b_pixels) {
            const int candidate = a_pixels > b_pixels ? 0 : 1;
            const int selected = _fusion_audio_source.load(std::memory_order_acquire);
            if (candidate == selected) {
              pending_audio_source = -1;
            } else if (candidate != pending_audio_source) {
              pending_audio_source = candidate;
              pending_audio_source_since_ms = now_ms();
            } else if (now_ms() - pending_audio_source_since_ms >= 100) {
              update_fusion_audio_source(candidate);
              pending_audio_source = -1;
            }
          } else {
            // Equal or unavailable contribution: retain the previous valid receiver.
            pending_audio_source = -1;
          }
        }
        const PictureOpts picture = _picture.load(std::memory_order_relaxed);
        current->assembler.set_diagnostics_enabled(_diagnostic_active.load(std::memory_order_acquire));
        const bool time_output = _diagnostic_active.load(std::memory_order_acquire);
        if (time_output) _diagnostic_timing_producers.fetch_add(1, std::memory_order_seq_cst);
        if (time_output && _diagnostic_active.load(std::memory_order_acquire)) {
          const auto stage_start = std::chrono::steady_clock::now();
          current->assembler.push(result,
                                  std::span<const uint32_t>(current->output.data(), current->output.size()),
                                  current->output_sink,
                                  picture.strips, picture.smooth_lines);
          const uint64_t elapsed_ns = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::steady_clock::now() - stage_start).count());
          _diagnostic_frame_output.record(elapsed_ns, diagnostic_cpu_core());
        } else {
          current->assembler.push(result,
                                  std::span<const uint32_t>(current->output.data(), current->output.size()),
                                  current->output_sink,
                                  picture.strips, picture.smooth_lines);
        }
        if (time_output) _diagnostic_timing_producers.fetch_sub(1, std::memory_order_seq_cst);
      }
      // If the bounded drain consumed its full budget while either lane still has work,
      // schedule another pass rather than waiting for an unrelated future decoder block.
      if (rows == kFusionWorkerDrainBudget && (current->runtime.queue_depth_a() > 0 ||
          current->runtime.queue_depth_b() > 0)) {
        ++_fusion_worker_budget_exhaustions;
        kick_fusion_worker();
      }
      const double status_now_s = std::chrono::duration<double>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
      const int64_t t = now_ms();
      if (t - _fusion_status_t_ms >= 250) {
        FusionStatus snapshot;
        snapshot.active = true;
        snapshot.clock_state = current->runtime.clock_lock_status(status_now_s).state;
        snapshot.diagnostics = current->runtime.diagnostics();
        if (_diagnostic_active.load(std::memory_order_acquire)) {
          snapshot.queue_depth_a = current->runtime.queue_depth_a();
          snapshot.queue_depth_b = current->runtime.queue_depth_b();
          snapshot.overflow_a = current->runtime.overflow_a();
          snapshot.overflow_b = current->runtime.overflow_b();
          snapshot.queue_high_water_a = current->runtime.queue_high_water_a();
          snapshot.queue_high_water_b = current->runtime.queue_high_water_b();
          snapshot.last_overflow_time_a_ns = current->runtime.last_overflow_time_a_ns();
          snapshot.last_overflow_time_b_ns = current->runtime.last_overflow_time_b_ns();
          snapshot.assembler = current->assembler.diagnostics();
          snapshot.decoder_rows_a = current->decoded_rows_a.load(std::memory_order_relaxed);
          snapshot.decoder_rows_b = current->decoded_rows_b.load(std::memory_order_relaxed);
          snapshot.queued_rows_a = current->queued_rows_a.load(std::memory_order_relaxed);
          snapshot.queued_rows_b = current->queued_rows_b.load(std::memory_order_relaxed);
          snapshot.last_line_a_ns = current->last_line_a_ns.load(std::memory_order_relaxed);
          snapshot.last_line_b_ns = current->last_line_b_ns.load(std::memory_order_relaxed);
          snapshot.assembled_frames = current->assembled_frames.load(std::memory_order_relaxed);
          snapshot.last_assembled_frame_ns = current->last_assembled_frame_ns.load(std::memory_order_relaxed);
          snapshot.worker_budget_exhaustions = _fusion_worker_budget_exhaustions;
          snapshot.frame_gate_forwarded = _gate.forwarded();
          snapshot.frame_gate_hidden = _gate.hidden();
        }
        {
          std::lock_guard<std::mutex> l(_m);
          _fusion_status = snapshot;
        }
        _fusion_status_t_ms = t;
      }
    } else if (current) {
      std::lock_guard<std::mutex> l(_m);
      const std::string startup_error = _fusion_status.error;
      _fusion_status = FusionStatus{};
      _fusion_status.error = startup_error;
    } else {
      publish_load(now_ms());
      continue;
    }
    busy += std::chrono::duration<double>(std::chrono::steady_clock::now() - ta).count();
    publish_load(now_ms());
  }
}

// The steps of a scan or of a sweep's pass, from the first, each capture first just enough for the spectrum.
void Radio::start_steps(std::vector<double> plan) {
  _steps.start(std::move(plan), static_cast<size_t>(kPsdSpan * kFs));
  tune(_steps.hz(), 1);
}

// The step after this one, retuned to now (the chip settles while this one is analysed). False: the plan is done.
bool Radio::next_step() {
  if (!_steps.next()) return false;
  tune(_steps.hz(), 1);
  return true;
}

// A bank for the step under way: only those of its own retune, at 40 MS/s. True once its capture is whole.
bool Radio::capture_step(const Bank &b) {
  if (!b.tuned_to(_steps.hz(), kFs)) return false;
  unpack(b, kPathA, _iq);
  return _steps.take(_iq, b.seq, b.gen, b.centre_hz);
}

void Radio::handle_scan(Bank &b) {
  if (!_hdz_try.empty()) return handle_scan_hdz(b);  // its last part
  if (_steps.done() || !capture_step(b)) return;
  if (_steps.need() < static_cast<size_t>(kCapture * kFs)) {
    // spectrum first: a step with no candidate is done now; otherwise keep capturing for the sync check
    const std::vector<float> db = spectrum_db(_steps.iq());
    add_spectrum(db, _steps.centre_hz());
    StepSignals s = find_step_signals(db, kFs, ScanPlan::kEdge);
    add_extra_steps(_scan.step(_steps.centre_hz(), s.whole, s.cut));  // now, while the next retune is still to come
    _humps = std::move(s.whole);
    if (!_humps.empty()) {
      _steps.want(static_cast<size_t>(kCapture * kFs));
      return;
    }
  }
  scan_step_done();
}

// A signal that the scan's steps have only seen cut by an edge of one gets a step of its own (scan.h), taken right
// after this one. The sweep needs none: it finds signals in the band picture, which joins its steps.
void Radio::add_extra_steps(const std::vector<ScanPlan::Extra> &extra) {
  for (const auto &e : extra)
    KP_LOGI("scan: %.1f MHz step: extra step at %.1f MHz, for a signal at %.1f..%.1f MHz (0: an end no step saw), "
            "%.1f dB", _steps.centre_hz() / 1e6, e.hz / 1e6, e.lo_hz / 1e6, e.hi_hz / 1e6, e.snr_db);
  _steps.insert(ScanPlan::hz_of(extra));
}

void Radio::handle_sweep(Bank &b) {
  if (!capture_step(b)) return;
  if (!next_step()) {
    // a pass done: the next one, on the other grid. Unless a mode call came meanwhile: the next bank takes it up,
    // and a new sweep starts from its own first pass.
    std::vector<double> plan;
    {
      std::lock_guard<std::mutex> l(_m);
      if (_mode_epoch == _epoch_seen) _sweep.pass_done();
      plan = _sweep.pass();
    }
    start_steps(std::move(plan));
  }
  // the step just taken, while the chip retunes: measured with no lock held (its 12 ms of IQ in a row, which a TDD
  // frame or a burst shows in), then into the band picture
  const StepFindings f = _analysers.step(_steps.iq(), kFs, _steps.centre_hz(), ScanPlan::kEdge);
  std::lock_guard<std::mutex> l(_m);
  _band.add(f, now_ms());
}

void Radio::add_spectrum(const std::vector<float> &db, double centre_hz) {
  const std::vector<float> sm = smooth_db(db, kFs / db.size());
  std::lock_guard<std::mutex> l(_m);
  _band.add_levels(sm, kFs, centre_hz, ScanPlan::kEdge, now_ms());
}

void Radio::scan_step_done() {
  const double centre = _steps.centre_hz();  // the samples are centred on the hardware centre, not the request
  next_step();
  const std::vector<cf> x = _humps.empty() ? std::vector<cf>() : _steps.iq();
  const auto humps = _humps;
  std::vector<Pilot> found;
  for (const auto &h : humps) {
    const auto vc = check_video(x.data(), x.size(), kFs, h.offset_hz);
    const double mhz = (centre + h.offset_hz) / 1e6;
    KP_LOGI("scan: %.1f MHz hump %+.2f MHz (%.1f MHz wide, %.1f dB) -> %s %s lock %.2f", centre / 1e6,
            h.offset_hz / 1e6, h.width_hz / 1e6, h.snr_db, vc.video ? "VIDEO" : "no video", vc.std_name, vc.lock);
    if (!vc.video) continue;
    Pilot pl;
    pl.mhz = mhz;
    const auto *ch = nearest_channel(mhz);
    pl.name = ch ? ch->name : "";
    pl.std_name = vc.std_name;
    pl.snr_db = h.snr_db;
    pl.lock = vc.lock;
    pl.seen_ms = now_ms();
    found.push_back(pl);
  }
  const bool done = _steps.done();
  bool current;
  {
    std::lock_guard<std::mutex> l(_m);
    // A mode call made since this bank's mode was read (from another thread, while this step was analysed)
    // has the last word: the status shows its progress (a scan called again starts at 0), and the end of
    // this scan does not put a watch of its own choosing over it. The next bank takes that call up.
    current = _mode_epoch == _epoch_seen;
    if (current) {
      _step = _steps.at();
      _plan_n = _steps.size();  // with the extra steps given so far
    }
    // this step's pilots into the list, less any that is only a strong VTX's copy (pilots.h)
    for (const auto &c : _pilots.add(found, _resume_hz / 1e6))
      KP_LOGI("scan: %.1f MHz taken as a copy of %.1f MHz", c.mhz, c.of_mhz);
  }
  // the analog plan done: HDZero's channels where it saw something wide, then the end
  if (done && current && !start_hdz_steps()) finish_scan();
}

// After a scan: the pilot watched before, if this scan saw it, else the strongest it saw; nothing seen, the one asked
// for all the same; nothing asked for, idle. Not over a mode call made meanwhile.
void Radio::finish_scan() {
  std::lock_guard<std::mutex> l(_m);
  if (_mode_epoch != _epoch_seen) return;
  const WatchPick w = _pilots.watch_after_scan(_resume_hz / 1e6, _resume_kind);
  KP_LOGI("scan: done, %zu pilot(s), %zu extra step(s), %zu HDZero channel(s) tried%s", _pilots.list().size(),
          _scan.given(), _hdz_try.size(), w.mhz > 0 ? (w.kind == Kind::Hdz ? ", watching HDZero" : ", watching") : "");
  if (w.mhz > 0) {
    _watch_hz = w.mhz * 1e6;
    _watch_kind = w.kind;
    _mode = Mode::Watch;
  } else {
    _mode = Mode::Idle;
  }
  _mode_epoch++;
}

void Radio::handle_test(Bank &b) {
  if (std::fabs(b.fs - _test_fs) > 1) return;
  const int64_t t = now_ms();
  if (_test_t0_ms == 0) {
    _test_t0_ms = t;
    _test_last_seq = b.seq;
    _test_gen = b.gen;
    _test_runs = 1;
    KP_LOGI("test: first bank at %.1f MS/s (gen %u)", b.fs / 1e6, b.gen);
  } else if (b.gen != _test_gen) {
    _test_gen = b.gen;  // a stream restart (seq starts over): counted as a run, not as a gap
    _test_runs++;
    KP_LOGW("test: stream restarted (gen %u): %s", b.gen, _rx->status().last_fault.c_str());
  } else if (b.seq != _test_last_seq + 1) {
    _test_gaps++;
  }
  _test_last_seq = b.seq;
  _test_banks++;
  const double el = (t - _test_t0_ms) / 1000.0;
  const double expect = el * b.fs / wsdr::Stream8822b::kBankSamples;
  std::ostringstream o;
  o << "{\"rate_msps\":" << b.fs / 1e6 << ",\"seconds\":" << el << ",\"banks\":" << _test_banks
    << ",\"expected\":" << static_cast<uint64_t>(expect) << ",\"seq_gaps\":" << _test_gaps
    << ",\"stream_runs\":" << _test_runs
    << ",\"restarts\":" << _rx->status().restarts << ",\"queue_dropped\":" << _dropped.load()
    << ",\"done\":" << (el * 1000 >= _test_end_ms ? "true" : "false") << "}";
  std::lock_guard<std::mutex> l(_m);
  _test_result = o.str();
  // (not over a mode call made since this bank's mode was read: as at the end of a scan)
  if (el * 1000 >= _test_end_ms && _mode_epoch == _epoch_seen) {
    KP_LOGI("test: result %s", _test_result.c_str());
    _mode = Mode::Idle;
    _mode_epoch++;
  }
}

}  // namespace kp
