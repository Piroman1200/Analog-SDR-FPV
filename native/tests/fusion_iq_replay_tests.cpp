// Synthetic and recorded two-path IQ replay through separate FrontEnds and the FUS-008 runtime.
// Synthetic paths model independent receiver-local timestamp rates; the checked-in capture
// exercises the actual packed RTL8812BU A/B sample words and sequence-normalized sample clock.
#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <bit>
#include <string>
#include <iterator>
#include <fstream>
#include <cstring>
#include <memory>
#include <random>
#include <vector>

#include "decoder_tests.h"
#include "diagnostic_metrics.h"
#include "fusion_line_runtime.h"
#include "fusion_frame_assembler.h"

namespace {
using kp::cf;

bool check(bool value, const char *message) {
  if (!value) std::fprintf(stderr, "FAIL: %s\n", message);
  return value;
}

struct Path {
  double delay_samples = 0;
  double timestamp_drift = 0;
  double callback_delay_s = 0;
  double noise_sd = 0.1;
  uint64_t seed = 1;
  double phase = 0;
  double host_now = 200.0;
  std::mt19937 rng{1};
  std::normal_distribution<float> noise{0.0f, 1.0f};

  Path(double delay, double drift, double callback_delay, double noise_level, uint32_t random_seed)
      : delay_samples(delay), timestamp_drift(drift), callback_delay_s(callback_delay),
        noise_sd(noise_level), seed(random_seed), rng(random_seed) {}
};

int16_t signed_12(uint64_t value) {
  const int sample = static_cast<int>(value & 0x0fff);
  return static_cast<int16_t>((sample & 0x0800) ? sample - 4096 : sample);
}

uint16_t pack_12(float value) {
  const long rounded = std::lround(value);
  const long clipped = std::clamp(rounded, -2048L, 2047L);
  return static_cast<uint16_t>(static_cast<int16_t>(clipped)) & 0x0fff;
}

// Serialize the two spatial RX paths into the same 64-bit word layout as RTL8812BU Bank.data.
std::vector<uint8_t> make_sdfp_v2_block(const std::vector<cf> &a, const std::vector<cf> &b,
                                        uint64_t sequence, int64_t first_sample_ns) {
  if (a.size() != b.size()) return {};
  std::vector<uint8_t> packed(a.size() * 8);
  for (size_t i = 0; i < a.size(); ++i) {
    const uint64_t word =
        static_cast<uint64_t>(pack_12(a[i].real())) |
        (static_cast<uint64_t>(pack_12(a[i].imag())) << 12) |
        (static_cast<uint64_t>(pack_12(b[i].real())) << 24) |
        (static_cast<uint64_t>(pack_12(b[i].imag())) << 36);
    std::memcpy(packed.data() + i * 8, &word, sizeof(word));
  }
  std::vector<uint8_t> record(64 + packed.size());
  size_t used = 0;
  if (!kp::diagnostic_append_sdfp_v2_record(
          record.data(), record.size(), used, 1, sequence, first_sample_ns,
          kFs, 5.0e6, 0.0, 0.0f, 0, packed.data(), packed.size()) || used != record.size()) return {};
  return record;
}

bool decode_sdfp_v2_block(const std::vector<uint8_t> &record, std::vector<cf> &a, std::vector<cf> &b) {
  if (record.size() < 64 || record[0] != 'S' || record[1] != 'D' ||
      record[2] != 'F' || record[3] != 'P' || record[4] != 2 || record[5] != 0) return false;
  uint32_t payload_bytes = 0;
  std::memcpy(&payload_bytes, record.data() + 8, sizeof(payload_bytes));
  if (payload_bytes != record.size() - 64 || (payload_bytes % 8) != 0) return false;
  const size_t count = payload_bytes / 8;
  a.resize(count);
  b.resize(count);
  for (size_t i = 0; i < count; ++i) {
    uint64_t word = 0;
    std::memcpy(&word, record.data() + 64 + i * 8, sizeof(word));
    a[i] = cf(static_cast<float>(signed_12(word)), static_cast<float>(signed_12(word >> 12)));
    b[i] = cf(static_cast<float>(signed_12(word >> 24)), static_cast<float>(signed_12(word >> 36)));
  }
  return true;
}

std::vector<cf> make_iq_block(const Signal &signal, size_t first, size_t count, Path &path) {
  std::vector<cf> iq(count);
  constexpr double tuned_mhz = 5.0;
  constexpr double step = 2.0 * M_PI * 1e6 / kFs;
  for (size_t n = 0; n < count; ++n) {
    const double source = static_cast<double>(first + n) - path.delay_samples;
    const size_t lo = static_cast<size_t>(std::max(0.0, std::floor(source)));
    const size_t hi = std::min(lo + 1, signal.d.size() - 1);
    const double fraction = std::clamp(source - std::floor(source), 0.0, 1.0);
    const double video = signal.d[lo] + (signal.d[hi] - signal.d[lo]) * fraction;
    const double t = static_cast<double>(first + n) / kFs;
    const double fade = 0.78 + 0.22 * std::sin(2.0 * M_PI * 2.3 * t + path.seed * 0.01);
    const double amplitude = 1000.0 * fade;
    path.phase = std::remainder(path.phase + step * (tuned_mhz + video), 2.0 * M_PI);
    const float re = static_cast<float>(amplitude * std::cos(path.phase) + path.noise_sd * path.noise(path.rng));
    const float im = static_cast<float>(amplitude * std::sin(path.phase) + path.noise_sd * path.noise(path.rng));
    iq[n] = cf(re, im);
  }
  return iq;
}

bool replay_standard(const Tv &tv) {
  const Signal signal = video(0.40, on_the_grid, [&](Signal &s, int64_t line, double start) {
    uint32_t state = static_cast<uint32_t>(line + 1) * 0x9e3779b9u;
    for (double us = tv.pic0; us < tv.pic1; us += 0.1) {
      state ^= state << 13; state ^= state >> 17; state ^= state << 5;
      const float level = 0.25f + static_cast<float>((state >> 24) & 0xffu) * (1.2f / 255.0f);
      s.put(start + us * kUs, start + (us + 0.1) * kUs, level);
    }
  }, tv);
  kp::fusion::FusionRuntimeConfig config{};
  config.quality.require_colour = false;
  kp::fusion::FusionLineRuntime runtime({}, config);
  std::array<uint32_t, kp::kFusionLineMaxWidth> output{};
  size_t lines_a = 0, lines_b = 0, outputs = 0;
  bool dropped_b_row = false;
  bool clock_locked_for_drop = false;
  bool fused_after_drop_in_same_field = false;
  uint64_t same_field_fused_rows = 0;
  int64_t max_fused_row_in_dropped_field = -1;
  uint64_t first_fused_field_sequence = UINT64_MAX;
  uint64_t last_fused_field_sequence = UINT64_MAX;
  int64_t dropped_b_picture_row = -1;
  int dropped_b_field_parity = -1;
  uint64_t dropped_b_field_sequence = 0;
  bool queue_rejected = false;
  constexpr size_t block_size = 512;
  Path path_a(0.0, -35e-6, 0.0, 12.0, 11);
  Path path_b(3.25, 145e-6, 0.00012, 24.0, 29);

  const auto make_frontend = [&](Path &path, unsigned decoder_generation, size_t &line_count, bool lane_a) {
    Path *const path_ptr = &path;
    size_t *const line_count_ptr = &line_count;
    return std::make_unique<FrontEnd>(
        kFs, 5e6, [](const Frame &) {}, DecoderOpts{}, PictureOpts{},
        [path_ptr, line_count_ptr, &dropped_b_row, &dropped_b_picture_row,
         &dropped_b_field_parity, &dropped_b_field_sequence, &queue_rejected,
         &clock_locked_for_drop, &runtime, lane_a](const CompletedLine &line) {
          ++(*line_count_ptr);
          // Do not spend the recovery window while the runtime is still acquiring its
          // minimum-span clock fit. Drop a row only after fusion is already clock-locked.
          if (!lane_a && !dropped_b_row && clock_locked_for_drop && line.picture_row >= 50) {
            dropped_b_row = true;
            dropped_b_picture_row = line.picture_row;
            dropped_b_field_parity = line.field_parity;
            dropped_b_field_sequence = line.field_sequence;
            return;
          }
          const double jitter = (static_cast<int>(line.picture_row % 5) - 2) * 0.00002;
          const double host_arrival = path_ptr->host_now + path_ptr->callback_delay_s + jitter;
          const bool accepted = lane_a ? runtime.push_a(line, host_arrival)
                                       : runtime.push_b(line, host_arrival);
          if (!accepted) {
            queue_rejected = true;
            static bool logged_a = false, logged_b = false;
            bool &logged = lane_a ? logged_a : logged_b;
            if (!logged) {
              logged = true;
              std::fprintf(stderr,
                  "queue rejected %s row: id=%d parity=%d row=%lld src=%.9f completion=%.9f "
                  "width=%d valid=%d pixels=%d samples=%d src_valid=%d completion_valid=%d\n",
                  lane_a ? "A" : "B", line.identity_valid, line.field_parity,
                  static_cast<long long>(line.picture_row), line.source_line_time_estimate,
                  line.row_completion_time_estimate, line.width, line.identity_valid, line.pixels != nullptr,
                  line.samples_valid, line.source_line_time_valid, line.row_completion_time_valid);
            }
          }
        },
        LineSinkIdentity{1, decoder_generation, true});
  };

  auto fe_a = make_frontend(path_a, 101, lines_a, true);
  auto fe_b = make_frontend(path_b, 202, lines_b, false);

  for (size_t at = 0; at < signal.d.size(); at += block_size) {
    const size_t count = std::min(block_size, signal.d.size() - at);
    const auto source_iq_a = make_iq_block(signal, at, count, path_a);
    const auto source_iq_b = make_iq_block(signal, at, count, path_b);
    const auto record = make_sdfp_v2_block(source_iq_a, source_iq_b, at / block_size,
                                           static_cast<int64_t>(at * 1e9 / kFs));
    std::vector<cf> iq_a, iq_b;
    if (record.empty() || !decode_sdfp_v2_block(record, iq_a, iq_b)) {
      std::fprintf(stderr, "SDFP v2 raw block did not replay\n");
      return false;
    }
    std::vector<float> demod_a, demod_b;
    fe_a->demod(iq_a.data(), iq_a.size(), demod_a);
    fe_b->demod(iq_b.data(), iq_b.size(), demod_b);

    const double source_a = 200.0 + (static_cast<double>(at + count - 1) / kFs) *
                                       (1.0 + path_a.timestamp_drift);
    const double source_b = 200.003 + (static_cast<double>(at + count - 1) / kFs) *
                                       (1.0 + path_b.timestamp_drift);
    const double host_now = 200.0 + static_cast<double>(at + count - 1) / kFs;
    path_a.host_now = host_now;
    path_b.host_now = host_now;
    fe_a->decode(demod_a, source_a);
    fe_b->decode(demod_b, source_b);

    const double process_now = host_now + 0.003;
    for (int drain = 0; drain < 16; ++drain) {
      const auto result = runtime.process(process_now, output);
      if (result.output == kp::fusion::FusionRuntimeOutput::None) break;
      ++outputs;
      if (result.output == kp::fusion::FusionRuntimeOutput::Fused) {
        if (first_fused_field_sequence == UINT64_MAX) first_fused_field_sequence = result.field_sequence;
        last_fused_field_sequence = result.field_sequence;
        if (dropped_b_row && result.field_parity == dropped_b_field_parity &&
            result.field_sequence == dropped_b_field_sequence) {
          ++same_field_fused_rows;
          max_fused_row_in_dropped_field = std::max(max_fused_row_in_dropped_field, result.picture_row);
          if (result.picture_row > dropped_b_picture_row) fused_after_drop_in_same_field = true;
        }
      }
      if (result.width != 720 || result.picture_row < 0 ||
          result.field_parity < 0 || result.field_parity > 1) {
        std::fprintf(stderr, "invalid %s output row metadata\n", tv.std.name);
        return false;
      }
    }
    clock_locked_for_drop = runtime.clock_lock_status(process_now).state == kp::FusionClockLockState::Locked;
  }

  const double host_end = 200.0 + static_cast<double>(signal.d.size() - 1) / kFs + 0.003;
  const auto status = runtime.clock_lock_status(host_end);
  const auto &diag = runtime.diagnostics();
  if (!fused_after_drop_in_same_field) {
    std::fprintf(stderr, "%s dropped B identity: field=%llu parity=%d row=%lld; same-field fused=%llu max-row=%lld; fused field-sequence range=%llu..%llu\n",
                 tv.std.name, static_cast<unsigned long long>(dropped_b_field_sequence),
                 dropped_b_field_parity, static_cast<long long>(dropped_b_picture_row),
                 static_cast<unsigned long long>(same_field_fused_rows),
                 static_cast<long long>(max_fused_row_in_dropped_field),
                 static_cast<unsigned long long>(first_fused_field_sequence),
                 static_cast<unsigned long long>(last_fused_field_sequence));
  }
  std::fprintf(stderr, "queue rejection causes: A payload=%llu source-regress=%llu completion-regress=%llu; B payload=%llu source-regress=%llu completion-regress=%llu\n",
      static_cast<unsigned long long>(runtime.invalid_payload_a()), static_cast<unsigned long long>(runtime.source_time_regressions_a()), static_cast<unsigned long long>(runtime.completion_time_regressions_a()),
      static_cast<unsigned long long>(runtime.invalid_payload_b()), static_cast<unsigned long long>(runtime.source_time_regressions_b()), static_cast<unsigned long long>(runtime.completion_time_regressions_b()));

  const bool ok = check(fe_a->stats().acquisitions > 0 && fe_a->stats().losses == 0,
                        "A decoder locks without losses") &&
                   check(fe_b->stats().acquisitions > 0 && fe_b->stats().losses == 0,
                        "B decoder locks without losses") &&
                   check(lines_a > 100 && lines_b > 100, "both paths produce completed rows") &&
                   check(dropped_b_row, "one B callback is dropped") &&
                   check(!queue_rejected, "all completed rows offered to the runtime are accepted") &&
                   check(status.state == kp::FusionClockLockState::Locked,
                        "independent receiver timestamp clocks acquire relative lock") &&
                   check(diag.fused_rows > 0 && outputs > 0,
                        "runtime emits fused rows during independent IQ replay") &&
                   check(fused_after_drop_in_same_field,
                        "runtime resumes fused output on a later B row in the same field") &&
                   check(runtime.queue_depth_a() <= kp::fusion::FusionLineRuntime::kQueueCapacity &&
                         runtime.queue_depth_b() <= kp::fusion::FusionLineRuntime::kQueueCapacity,
                        "both completed-row queues remain bounded");

  if (ok) {
    std::printf("%s dual-IQ replay: A=%zu rows B=%zu rows fused=%llu drift=%.1f ppm max-skew=%.3f ms\n",
                tv.std.name, lines_a, lines_b,
                static_cast<unsigned long long>(diag.fused_rows), diag.last_clock_drift_ppm,
                diag.maximum_absolute_pair_skew_s * 1000.0);
  }
  return ok;
}

uint16_t zip_u16(const uint8_t *p) {
  return static_cast<uint16_t>(p[0]) |
         static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}
uint32_t zip_u32(const uint8_t *p) {
  return static_cast<uint32_t>(p[0]) |
         (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}
uint64_t zip_u64(const uint8_t *p) {
  uint64_t value = 0;
  for (unsigned i = 0; i < 8; ++i) value |= static_cast<uint64_t>(p[i]) << (8 * i);
  return value;
}
double zip_f64(const uint8_t *p) {
  return std::bit_cast<double>(zip_u64(p));
}
int64_t zip_i64(const uint8_t *p) {
  return std::bit_cast<int64_t>(zip_u64(p));
}

std::vector<uint8_t> read_stored_zip_entry(const char *path, const char *wanted) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  const std::vector<uint8_t> archive((std::istreambuf_iterator<char>(input)), {});
  if (archive.size() < 22) return {};
  const size_t search_start = archive.size() > 65557 ? archive.size() - 65557 : 0;
  size_t eocd = archive.size();
  for (size_t pos = archive.size() - 22;; --pos) {
    if (zip_u32(archive.data() + pos) == 0x06054b50u) { eocd = pos; break; }
    if (pos == search_start) break;
  }
  if (eocd == archive.size()) return {};
  const uint16_t entries = zip_u16(archive.data() + eocd + 10);
  size_t pos = zip_u32(archive.data() + eocd + 16);
  for (uint16_t i = 0; i < entries; ++i) {
    if (pos > archive.size() || archive.size() - pos < 46 ||
        zip_u32(archive.data() + pos) != 0x02014b50u) return {};
    const uint16_t method = zip_u16(archive.data() + pos + 10);
    const uint32_t compressed = zip_u32(archive.data() + pos + 20);
    const uint32_t uncompressed = zip_u32(archive.data() + pos + 24);
    const uint16_t name_len = zip_u16(archive.data() + pos + 28);
    const uint16_t extra_len = zip_u16(archive.data() + pos + 30);
    const uint16_t comment_len = zip_u16(archive.data() + pos + 32);
    const uint32_t local_offset = zip_u32(archive.data() + pos + 42);
    if (static_cast<size_t>(name_len) > archive.size() - pos - 46) return {};
    const std::string name(reinterpret_cast<const char *>(archive.data() + pos + 46), name_len);
    if (name == wanted) {
      if (method != 0 || compressed != uncompressed ||
          local_offset > archive.size() || archive.size() - local_offset < 30 ||
          zip_u32(archive.data() + local_offset) != 0x04034b50u) return {};
      const size_t data_offset = static_cast<size_t>(local_offset) + 30 +
          zip_u16(archive.data() + local_offset + 26) +
          zip_u16(archive.data() + local_offset + 28);
      if (data_offset > archive.size() || uncompressed > archive.size() - data_offset) return {};
      return std::vector<uint8_t>(archive.begin() + static_cast<std::ptrdiff_t>(data_offset),
                                  archive.begin() + static_cast<std::ptrdiff_t>(data_offset + uncompressed));
    }
    const size_t advance = 46u + name_len + extra_len + comment_len;
    if (advance > archive.size() - pos) return {};
    pos += advance;
  }
  return {};
}

bool replay_diagnostic_capture() {
#ifndef FPVDROID_CAPTURE_FIXTURE
  std::fprintf(stderr, "capture replay fixture path was not configured\n");
  return false;
#else
  const auto raw = read_stored_zip_entry(FPVDROID_CAPTURE_FIXTURE, "dongle-output.bin");
  if (raw.empty()) {
    std::fprintf(stderr, "could not extract stored dongle-output.bin from diagnostic ZIP\n");
    return false;
  }

  kp::fusion::FusionRuntimeConfig config{};
  config.quality.require_colour = false;
  kp::fusion::FusionLineRuntime runtime({}, config);
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(DecoderOpts{}.width);
  assembler.set_max_gap_rows(32);
  std::array<uint32_t, kp::kFusionLineMaxWidth> output{};
  size_t lines_a = 0, lines_b = 0, fused = 0, fallback = 0, batches = 0;
  bool bad_frame = false;
  uint64_t queue_rejections = 0;
  uint64_t assembler_push_rejections = 0;
  double arrival_a = 0.0, arrival_b = 0.0;
  kp::FrameSink frame_sink = [&](const kp::Frame &frame) {
    ++batches;
    if (frame.y0 < 0 || frame.y1 <= frame.y0 || frame.y1 > 576) bad_frame = true;
  };

  kp::ReceiverSampleTimeline timeline;
  std::unique_ptr<FrontEnd> fe_a, fe_b;
  uint32_t stream_generation = 0;
  uint64_t previous_sequence = 0;
  double sample_rate = 0.0;
  size_t offset = 0, records = 0, replayed = 0;
  while (offset < raw.size()) {
    if (raw.size() - offset < 64 || std::memcmp(raw.data() + offset, "SDFP", 4) != 0 ||
        zip_u16(raw.data() + offset + 4) != 2 || zip_u16(raw.data() + offset + 6) != 64) {
      std::fprintf(stderr, "invalid SDFP v2 record at byte %zu\n", offset);
      return false;
    }
    const uint32_t payload_bytes = zip_u32(raw.data() + offset + 8);
    const uint32_t generation = zip_u32(raw.data() + offset + 12);
    const uint64_t sequence = zip_u64(raw.data() + offset + 16);
    const int64_t first_sample_ns = zip_i64(raw.data() + offset + 24);
    const double fs = zip_f64(raw.data() + offset + 32);
    const double shift_hz = zip_f64(raw.data() + offset + 48);
    if (payload_bytes % 8 != 0 || payload_bytes > raw.size() - offset - 64 ||
        !std::isfinite(fs) || fs <= 0.0) {
      std::fprintf(stderr, "invalid SDFP payload metadata at record %zu\n", records);
      return false;
    }
    ++records;
    const size_t sample_count = payload_bytes / 8;
    if (sample_count == 0) return false;
    const uint8_t *payload = raw.data() + offset + 64;
    offset += 64 + payload_bytes;

    // The trigger clipped the first banks. Start at the first complete receiver bank,
    // then reconstruct the sample timeline from sequence and sample count, as live code does.
    if (!fe_a) {
      if (sample_count != 8192) continue;
      stream_generation = generation;
      sample_rate = fs;
      const double centre_shift = shift_hz;
      fe_a = std::make_unique<FrontEnd>(
          sample_rate, centre_shift, [](const Frame &) {}, DecoderOpts{}, PictureOpts{},
          [&](const CompletedLine &line) {
            ++lines_a;
            if (!runtime.push_a(line, arrival_a)) ++queue_rejections;
          }, LineSinkIdentity{stream_generation, 1, true});
      fe_b = std::make_unique<FrontEnd>(
          sample_rate, centre_shift, [](const Frame &) {}, DecoderOpts{}, PictureOpts{},
          [&](const CompletedLine &line) {
            ++lines_b;
            if (!runtime.push_b(line, arrival_b)) ++queue_rejections;
          }, LineSinkIdentity{stream_generation, 2, true});
    }
    if (generation != stream_generation || std::abs(fs - sample_rate) > 1.0 ||
        (replayed != 0 && sequence != previous_sequence + 1)) {
      std::fprintf(stderr, "capture generation/rate/sequence changed during replay\n");
      return false;
    }

    const int64_t observed_last_ns = first_sample_ns + static_cast<int64_t>(
        std::llround(static_cast<double>(sample_count - 1) * 1e9 / fs));
    bool contiguous = false;
    const int64_t normalized_last_ns = kp::normalize_bank_last_sample_ns(
        timeline, observed_last_ns, generation, sequence, sample_count, fs, contiguous);
    if (replayed != 0 && !contiguous) {
      std::fprintf(stderr, "capture sample timeline unexpectedly lost contiguity\n");
      return false;
    }
    const double t_end = static_cast<double>(normalized_last_ns) * 1e-9;
    arrival_a = t_end + 0.002;
    arrival_b = t_end + 0.002;
    std::vector<cf> iq_a(sample_count), iq_b(sample_count);
    for (size_t i = 0; i < sample_count; ++i) {
      const uint64_t word = zip_u64(payload + i * 8);
      iq_a[i] = cf(static_cast<float>(signed_12(word)),
                   static_cast<float>(signed_12(word >> 12)));
      iq_b[i] = cf(static_cast<float>(signed_12(word >> 24)),
                   static_cast<float>(signed_12(word >> 36)));
    }
    std::vector<float> demod_a, demod_b;
    fe_a->demod(iq_a.data(), iq_a.size(), demod_a);
    fe_b->demod(iq_b.data(), iq_b.size(), demod_b);
    fe_a->decode(demod_a, t_end);
    fe_b->decode(demod_b, t_end);

    const double process_now = t_end + 0.004;
    for (int drain = 0; drain < 32; ++drain) {
      const auto result = runtime.process(process_now, output);
      if (result.output == kp::fusion::FusionRuntimeOutput::None) break;
      if (result.output == kp::fusion::FusionRuntimeOutput::Fused) ++fused;
      else if (result.output == kp::fusion::FusionRuntimeOutput::SingleA ||
               result.output == kp::fusion::FusionRuntimeOutput::SingleB) ++fallback;
      if (!assembler.push(result, std::span<const uint32_t>(output.data(), output.size()),
                          frame_sink, true, true)) ++assembler_push_rejections;
    }
    previous_sequence = sequence;
    ++replayed;
  }

  const auto &assembly = assembler.diagnostics();
  const auto &fusion = runtime.diagnostics();
  std::fprintf(stderr,
      "device capture replay: records=%zu replayed=%zu A-lines=%zu B-lines=%zu fused=%zu fallback=%zu "
      "assembled=%llu batches=%zu fields=%llu row-order-rejects=%llu pair-rejects=%llu\n",
      records, replayed, lines_a, lines_b, fused, fallback,
      static_cast<unsigned long long>(assembly.accepted_rows), batches,
      static_cast<unsigned long long>(assembly.completed_fields),
      static_cast<unsigned long long>(assembly.row_order_rejections),
      static_cast<unsigned long long>(fusion.pair_rejections));
  std::fprintf(stderr, "capture replay clock: observations=%llu rejections=%llu\n",
      static_cast<unsigned long long>(fusion.clock_observations),
      static_cast<unsigned long long>(fusion.clock_rejections));
  std::fprintf(stderr, "capture replay rejects: queue=%llu assembler-push=%llu\n",
      static_cast<unsigned long long>(queue_rejections),
      static_cast<unsigned long long>(assembler_push_rejections));
  const bool ok =
      check(replayed > 100, "device capture contains enough complete receiver banks") &&
      check(lines_a > 0 && lines_b > 0, "both real receiver paths decode completed video rows") &&
      check(fallback > 0 && fusion.fallback_a_rows + fusion.fallback_b_rows > 0,
            "short real capture produces valid single-path fallback rows while clock lock is acquiring") &&
      check(assembly.accepted_rows > 0 && assembly.published_batches > 0,
            "real decoded rows assemble into display strips") &&
      check(assembly.row_order_rejections == 0, "real capture has no field row-order discontinuities") &&
      check(queue_rejections == 0, "real capture rows are accepted by the bounded Fusion queues") &&
      check(assembler_push_rejections == 0,
            "real capture rows are accepted by the frame assembler") &&
      check(!bad_frame, "real capture replay has valid frame geometry");
  return ok;
#endif
}

}  // namespace

int main(int argc, char **argv) {
  // CTest invokes each mode independently so the recorded-SDR CI gate cannot
  // be masked by a synthetic PAL/NTSC regression (or vice versa).
  const bool synthetic_only = argc == 2 && std::strcmp(argv[1], "--synthetic-only") == 0;
  const bool recorded_only = argc == 2 && std::strcmp(argv[1], "--recorded-only") == 0;
  if (argc > 2 || (argc == 2 && !synthetic_only && !recorded_only)) {
    std::fprintf(stderr, "Usage: %s [--synthetic-only|--recorded-only]\n", argv[0]);
    return 2;
  }

  if (!recorded_only) {
    const bool ntsc = replay_standard(kNtscTv);
    const bool pal = replay_standard(kPalTv);
    if (!ntsc || !pal) return 1;
  }
  if (!synthetic_only && !replay_diagnostic_capture()) return 1;

  if (synthetic_only) std::puts("Synthetic PAL/NTSC dual-IQ fusion replay passed");
  else if (recorded_only) std::puts("Recorded SDR dual-IQ fusion replay passed");
  else std::puts("Synthetic and device-capture dual-IQ fusion replay passed");
  return 0;
}
