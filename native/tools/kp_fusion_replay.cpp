// Replay two recorded receiver lanes through the production Fusion line runtime and field assembler.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "dc_restore.h"
#include "fusion_frame_assembler.h"
#include "fusion_line_runtime.h"
#include "frame_gate.h"
#include "optical_line_capture.h"
#include "video.h"

using namespace kp;

namespace {
constexpr size_t kBlockSamples = 65536;
struct LineMeta {
  int width = 0;
  bool pal = false;
  int parity = -1;
  int64_t row = -1;
  bool pal_v_switched = false;
  bool samples_valid = false;
  bool hsync_locked = false;
  bool holdover = false;
  uint64_t field_sequence = 0;
  uint64_t stream_epoch = 0;
  double source_time_s = 0;
};
struct RowGapStats {
  uint64_t gaps = 0, large_gaps = 0, early_row_resets = 0;
  uint64_t field_sequence_changes = 0, stream_epoch_changes = 0;
  int max_gap = 0;
};
RowGapStats row_gap_stats(const std::vector<LineMeta> &lines) {
  RowGapStats stats;
  for (size_t i = 1; i < lines.size(); ++i) {
    const auto &previous = lines[i - 1];
    const auto &current = lines[i];
    const int field_rows = current.pal ? 288 : 242;
    if (current.row == 0 && previous.row >= 0 && previous.row < field_rows - 32)
      ++stats.early_row_resets;
    if (current.row > 0 && previous.row > 0 &&
        current.parity == previous.parity && current.field_sequence == previous.field_sequence) {
      const int gap = static_cast<int>(current.row - previous.row - 1);
      if (gap > 0) {
        ++stats.gaps;
        stats.max_gap = std::max(stats.max_gap, gap);
        if (gap > 32) ++stats.large_gaps;
      }
    }
    if (current.row > 0 && previous.row > 0 &&
        current.field_sequence != previous.field_sequence) ++stats.field_sequence_changes;
    if (current.row > 0 && previous.row > 0 &&
        current.stream_epoch != previous.stream_epoch) ++stats.stream_epoch_changes;
  }
  return stats;
}

bool read_iq(FILE *file, std::vector<int16_t> &raw, std::vector<cf> &iq, size_t want, size_t &count) {
  count = std::fread(raw.data(), 4, std::min(want, kBlockSamples), file);
  for (size_t i = 0; i < count; ++i)
    iq[i] = cf(raw[2 * i] / 16.f, raw[2 * i + 1] / 16.f);
  return !std::ferror(file);
}
}

int main(int argc, char **argv) {
  if (argc != 7 || std::string(argv[3]) != "--fs" || std::string(argv[5]) != "--offset") {
    std::fprintf(stderr, "usage: kp_fusion_replay RECEIVER_A.cs16 RECEIVER_B.cs16 --fs HZ --offset HZ\n");
    return 2;
  }
  const std::string file_a = argv[1], file_b = argv[2];
  const double fs = std::atof(argv[4]);
  const double offset = std::atof(argv[6]);
  if (!(fs > 0.0) || !std::isfinite(fs) || !std::isfinite(offset)) return 2;

  FILE *a = std::fopen(file_a.c_str(), "rb");
  FILE *b = std::fopen(file_b.c_str(), "rb");
  if (!a || !b) {
    std::perror("opening receiver lane recording");
    if (a) std::fclose(a);
    if (b) std::fclose(b);
    return 1;
  }

  DecoderOpts decoder;
  PictureOpts picture;
  picture.strips = true;
  picture.smooth_lines = true;
  picture.comb = true;

  fusion::FusionLineRuntime runtime(FusionClockCalibration{});
  runtime.set_diagnostics_enabled(true);
  fusion::FusionFieldAssembler assembler;
  assembler.prepare(decoder.width);
  assembler.set_output_generation(1);
  assembler.set_max_gap_rows(32);
  assembler.set_diagnostics_enabled(true);

  OpticalLineCapture optical;
  optical.begin_capture();
  optical.set_enabled(true);
  uint64_t frame_callbacks = 0, rows = 0, push_rejects_a = 0, push_rejects_b = 0;
  int frame_width = 0, frame_height = 0;
  std::map<uint64_t, std::set<int>> rows_by_field;
  FrameSink output_sink = [&](const Frame &frame) {
    ++frame_callbacks;
    frame_width = frame.width;
    frame_height = frame.height;
    optical.push_frame(frame);
    OpticalLineSample sample;
    while (optical.pop(sample)) {
      ++rows;
      rows_by_field[sample.field_sequence].insert(sample.picture_row);
    }
  };

  FrameGate frame_gate(output_sink);
  const FrameSink selected_output_sink = frame_gate.sink();
  double arrival_time_s = 0.0;
  std::vector<LineMeta> line_meta_a, line_meta_b;
  int last_output_row = -1, last_output_parity = -1;
  uint64_t early_row_zero_restarts = 0, backwards_rows = 0, parity_changes_mid_field = 0;
  uint64_t forward_gaps = 0, large_forward_gaps = 0;
  int max_forward_gap = 0;
  uint64_t input_generation_changes_mid_field = 0, decoder_generation_changes_mid_field = 0;
  uint64_t field_sequence_changes_mid_field = 0;
  uint64_t last_input_generation = 0, last_decoder_generation = 0, last_field_sequence = 0;
  const FrameSink unused_frames = [](const Frame &) {};
  FrontEnd fe_a(fs, offset, unused_frames, decoder, picture,
      [&](const CompletedLine &line) {
        line_meta_a.push_back({line.width, line.pal, line.field_parity, line.picture_row,
                               line.pal_v_switched, line.samples_valid, line.hsync_locked,
                               line.holdover, line.field_sequence, line.stream_epoch,
                               line.source_line_time_estimate});
        if (!runtime.push_a(line, arrival_time_s)) ++push_rejects_a;
      }, LineSinkIdentity{1, 1, true});
  FrontEnd fe_b(fs, offset, unused_frames, decoder, picture,
      [&](const CompletedLine &line) {
        line_meta_b.push_back({line.width, line.pal, line.field_parity, line.picture_row,
                               line.pal_v_switched, line.samples_valid, line.hsync_locked,
                               line.holdover, line.field_sequence, line.stream_epoch,
                               line.source_line_time_estimate});
        if (!runtime.push_b(line, arrival_time_s)) ++push_rejects_b;
      }, LineSinkIdentity{1, 2, true});

  DcRestore dc_a(fs), dc_b(fs);
  dc_a.measure(true);
  dc_b.measure(true);
  std::vector<int16_t> raw_a(2 * kBlockSamples), raw_b(2 * kBlockSamples);
  std::vector<cf> iq_a(kBlockSamples), iq_b(kBlockSamples);
  std::vector<float> discriminator_a, discriminator_b;
  std::array<uint32_t, kFusionLineMaxWidth> fusion_pixels{};

  auto drain_fusion = [&](double now_s) {
    for (size_t budget = 0; budget < 512; ++budget) {
      const auto result = runtime.process(now_s, std::span<uint32_t>(fusion_pixels.data(), fusion_pixels.size()));
      if (result.output == fusion::FusionRuntimeOutput::None) break;
      const int field_rows = result.pal ? 288 : 242;
      if (last_output_row >= 0) {
        if (result.picture_row == 0 && last_output_row < field_rows - 32) ++early_row_zero_restarts;
        if (result.picture_row > 0 && result.picture_row < last_output_row) ++backwards_rows;
        if (result.picture_row > last_output_row + 1) {
          const int gap = result.picture_row - last_output_row - 1;
          ++forward_gaps;
          max_forward_gap = std::max(max_forward_gap, gap);
          if (gap > 32) ++large_forward_gaps;
        }
        if (result.picture_row > 0 && result.field_parity != last_output_parity) ++parity_changes_mid_field;
        if (result.picture_row > 0 && result.input_generation != last_input_generation)
          ++input_generation_changes_mid_field;
        if (result.picture_row > 0 && result.decoder_generation != last_decoder_generation)
          ++decoder_generation_changes_mid_field;
        if (result.picture_row > 0 && result.field_sequence != last_field_sequence)
          ++field_sequence_changes_mid_field;
      }
      last_output_row = result.picture_row;
      last_output_parity = result.field_parity;
      last_input_generation = result.input_generation;
      last_decoder_generation = result.decoder_generation;
      last_field_sequence = result.field_sequence;
      assembler.push(result,
                     std::span<const uint32_t>(fusion_pixels.data(), fusion_pixels.size()),
                     selected_output_sink, picture.strips, picture.smooth_lines);
    }
  };

  size_t done = 0;
  bool read_error = false;
  while (true) {
    size_t count_a = 0, count_b = 0;
    if (!read_iq(a, raw_a, iq_a, kBlockSamples, count_a) ||
        !read_iq(b, raw_b, iq_b, kBlockSamples, count_b)) {
      read_error = true;
      break;
    }
    if (count_a != count_b) {
      std::fprintf(stderr, "lane length mismatch at sample %zu: A=%zu B=%zu\n", done, count_a, count_b);
      read_error = true;
      break;
    }
    if (count_a == 0) break;

    dc_a.run(iq_a.data(), count_a);
    dc_b.run(iq_b.data(), count_b);
    fe_a.demod(iq_a.data(), count_a, discriminator_a);
    fe_b.demod(iq_b.data(), count_b, discriminator_b);
    arrival_time_s = static_cast<double>(done + count_a) / fs;
    fe_a.decode(discriminator_a, arrival_time_s);
    fe_b.decode(discriminator_b, arrival_time_s);
    done += count_a;
    drain_fusion(arrival_time_s);
  }

  // Let the same bounded single-source fallback deadlines used by the live worker expire,
  // then drain any final rows. The paired-lane replay should normally have no unmatched tail.
  double flush_time_s = static_cast<double>(done) / fs;
  for (int i = 0; i < 100; ++i) {
    flush_time_s += 0.001;
    drain_fusion(flush_time_s);
    if (runtime.queue_depth_a() == 0 && runtime.queue_depth_b() == 0) break;
  }
  std::fclose(a);
  std::fclose(b);

  uint64_t complete_fields = 0;
  const int expected_rows = frame_height > 0 ? frame_height / 2 : 0;
  for (const auto &field : rows_by_field)
    if (expected_rows > 0 && field.second.size() == static_cast<size_t>(expected_rows) &&
        !field.second.empty() && *field.second.begin() == 0 &&
        *field.second.rbegin() == expected_rows - 1) ++complete_fields;

  const auto count_hsync = [](const std::vector<LineMeta> &lines) {
    return static_cast<uint64_t>(std::count_if(lines.begin(), lines.end(),
        [](const LineMeta &line) { return line.hsync_locked; }));
  };
  const auto count_holdover = [](const std::vector<LineMeta> &lines) {
    return static_cast<uint64_t>(std::count_if(lines.begin(), lines.end(),
        [](const LineMeta &line) { return line.holdover; }));
  };
  const auto count_samples = [](const std::vector<LineMeta> &lines) {
    return static_cast<uint64_t>(std::count_if(lines.begin(), lines.end(),
        [](const LineMeta &line) { return line.samples_valid; }));
  };
  const uint64_t input_a_hsync = count_hsync(line_meta_a), input_b_hsync = count_hsync(line_meta_b);
  const uint64_t input_a_holdover = count_holdover(line_meta_a), input_b_holdover = count_holdover(line_meta_b);
  const uint64_t input_a_samples = count_samples(line_meta_a), input_b_samples = count_samples(line_meta_b);
  const RowGapStats input_a_gaps = row_gap_stats(line_meta_a);
  const RowGapStats input_b_gaps = row_gap_stats(line_meta_b);

  uint64_t input_time_pairs = 0, input_identity_pairs = 0, input_row_mismatch = 0;
  uint64_t input_parity_mismatch = 0, input_pal_v_mismatch = 0;
  uint64_t input_hsync_both = 0, input_holdover_both = 0;
  uint64_t input_samples_both = 0;
  double input_max_skew_us = 0.0;
  int input_min_row_delta = 0, input_max_row_delta = 0;
  size_t meta_a = 0, meta_b = 0;
  while (meta_a < line_meta_a.size() && meta_b < line_meta_b.size()) {
    const auto &ma = line_meta_a[meta_a];
    const auto &mb = line_meta_b[meta_b];
    const double skew = ma.source_time_s - mb.source_time_s;
    if (std::abs(skew) <= 0.0015) {
      ++input_time_pairs;
      input_max_skew_us = std::max(input_max_skew_us, std::abs(skew) * 1e6);
      if (ma.width == mb.width && ma.pal == mb.pal && ma.parity == mb.parity &&
          ma.row == mb.row) ++input_identity_pairs;
      if (ma.row != mb.row) ++input_row_mismatch;
      if (ma.parity != mb.parity) ++input_parity_mismatch;
      if (ma.pal_v_switched != mb.pal_v_switched) ++input_pal_v_mismatch;
      if (ma.hsync_locked && mb.hsync_locked) ++input_hsync_both;
      if (!ma.holdover && !mb.holdover) ++input_holdover_both;
      if (ma.samples_valid && mb.samples_valid) ++input_samples_both;
      const int delta = static_cast<int>(ma.row - mb.row);
      if (input_time_pairs == 1) input_min_row_delta = input_max_row_delta = delta;
      else {
        input_min_row_delta = std::min(input_min_row_delta, delta);
        input_max_row_delta = std::max(input_max_row_delta, delta);
      }
      ++meta_a;
      ++meta_b;
    } else if (skew < 0) {
      ++meta_a;
    } else {
      ++meta_b;
    }
  }

  const auto &runtime_stats = runtime.diagnostics();
  const auto &assembler_stats = assembler.diagnostics();
  std::fprintf(stderr,
      "fusion_replay samples=%zu fs=%.0f offset=%+.0f kHz frame_callbacks=%llu "
      "completed_fields=%llu complete_row_fields=%llu rejected_frames=%llu rows=%llu queue_drops=%llu "
      "push_rejects_a=%llu push_rejects_b=%llu fused_rows=%llu fallback_a_rows=%llu fallback_b_rows=%llu "
      "lost_rows=%llu clock_observations=%llu clock_rejections=%llu pair_rejections=%llu skew_rejections=%llu "
       "mismatch_rejections=%llu invalid_clock_rejections=%llu assembler_accepted_rows=%llu "
      "assembler_rejected_rows=%llu field_start_rejections=%llu row_order_rejections=%llu "
       "assembler_completed_fields=%llu assembler_aborted_fields=%llu frame_gate_forwarded=%llu frame_gate_hidden=%llu "
      "early_row_zero_restarts=%llu backwards_rows=%llu forward_gaps=%llu large_forward_gaps=%llu max_forward_gap=%d "
       "parity_changes_mid_field=%llu "
      "input_generation_changes_mid_field=%llu decoder_generation_changes_mid_field=%llu "
      "field_sequence_changes_mid_field=%llu input_meta_a=%llu input_meta_b=%llu "
      "input_time_pairs=%llu input_identity_pairs=%llu input_row_mismatch=%llu "
      "input_parity_mismatch=%llu input_pal_v_mismatch=%llu input_hsync_both=%llu input_holdover_both=%llu "
      "input_samples_both=%llu input_a_hsync=%llu input_b_hsync=%llu "
       "input_a_holdover=%llu input_b_holdover=%llu input_a_samples=%llu input_b_samples=%llu "
       "input_a_gaps=%llu/%llu max=%d resets=%llu seq_changes=%llu epoch_changes=%llu "
       "input_b_gaps=%llu/%llu max=%d resets=%llu seq_changes=%llu epoch_changes=%llu "
       "input_max_skew_us=%.2f input_row_delta=%d..%d "
      "standard=%s size=%dx%d\n",
      done, fs, offset / 1000.0,
      static_cast<unsigned long long>(frame_callbacks),
      static_cast<unsigned long long>(optical.frames_detected()),
      static_cast<unsigned long long>(complete_fields),
      static_cast<unsigned long long>(optical.frames_rejected()),
      static_cast<unsigned long long>(rows),
      static_cast<unsigned long long>(optical.dropped()),
      static_cast<unsigned long long>(push_rejects_a),
      static_cast<unsigned long long>(push_rejects_b),
      static_cast<unsigned long long>(runtime_stats.fused_rows),
      static_cast<unsigned long long>(runtime_stats.fallback_a_rows),
      static_cast<unsigned long long>(runtime_stats.fallback_b_rows),
      static_cast<unsigned long long>(runtime_stats.lost_rows),
      static_cast<unsigned long long>(runtime_stats.clock_observations),
      static_cast<unsigned long long>(runtime_stats.clock_rejections),
      static_cast<unsigned long long>(runtime_stats.pair_rejections),
      static_cast<unsigned long long>(runtime_stats.skew_rejections),
      static_cast<unsigned long long>(runtime_stats.mismatch_rejections),
      static_cast<unsigned long long>(runtime_stats.invalid_clock_rejections),
      static_cast<unsigned long long>(assembler_stats.accepted_rows),
      static_cast<unsigned long long>(assembler_stats.rejected_rows),
      static_cast<unsigned long long>(assembler_stats.field_start_rejections),
      static_cast<unsigned long long>(assembler_stats.row_order_rejections),
      static_cast<unsigned long long>(assembler_stats.completed_fields),
      static_cast<unsigned long long>(assembler_stats.aborted_fields),
      static_cast<unsigned long long>(frame_gate.forwarded()),
      static_cast<unsigned long long>(frame_gate.hidden()),
      static_cast<unsigned long long>(early_row_zero_restarts),
      static_cast<unsigned long long>(backwards_rows),
      static_cast<unsigned long long>(forward_gaps),
      static_cast<unsigned long long>(large_forward_gaps),
      max_forward_gap,
      static_cast<unsigned long long>(parity_changes_mid_field),
      static_cast<unsigned long long>(input_generation_changes_mid_field),
      static_cast<unsigned long long>(decoder_generation_changes_mid_field),
      static_cast<unsigned long long>(field_sequence_changes_mid_field),
      static_cast<unsigned long long>(line_meta_a.size()),
      static_cast<unsigned long long>(line_meta_b.size()),
      static_cast<unsigned long long>(input_time_pairs),
      static_cast<unsigned long long>(input_identity_pairs),
      static_cast<unsigned long long>(input_row_mismatch),
      static_cast<unsigned long long>(input_parity_mismatch),
      static_cast<unsigned long long>(input_pal_v_mismatch),
      static_cast<unsigned long long>(input_hsync_both),
      static_cast<unsigned long long>(input_holdover_both),
      static_cast<unsigned long long>(input_samples_both),
      static_cast<unsigned long long>(input_a_hsync),
      static_cast<unsigned long long>(input_b_hsync),
      static_cast<unsigned long long>(input_a_holdover),
      static_cast<unsigned long long>(input_b_holdover),
      static_cast<unsigned long long>(input_a_samples),
      static_cast<unsigned long long>(input_b_samples),
      static_cast<unsigned long long>(input_a_gaps.gaps),
      static_cast<unsigned long long>(input_a_gaps.large_gaps),
      input_a_gaps.max_gap,
      static_cast<unsigned long long>(input_a_gaps.early_row_resets),
      static_cast<unsigned long long>(input_a_gaps.field_sequence_changes),
      static_cast<unsigned long long>(input_a_gaps.stream_epoch_changes),
      static_cast<unsigned long long>(input_b_gaps.gaps),
      static_cast<unsigned long long>(input_b_gaps.large_gaps),
      input_b_gaps.max_gap,
      static_cast<unsigned long long>(input_b_gaps.early_row_resets),
      static_cast<unsigned long long>(input_b_gaps.field_sequence_changes),
      static_cast<unsigned long long>(input_b_gaps.stream_epoch_changes),
      input_max_skew_us, input_min_row_delta, input_max_row_delta,
      frame_height == 576 ? "PAL" : frame_height == 484 ? "NTSC" : "unknown",
      frame_width, frame_height);

  // Keep input/processing failures distinct from a replay that simply did not
  // reach its complete-field acceptance threshold. The Python harness independently
  // validates the original lane-pairing/integrity baseline before any tail-repeat.
  if (read_error) return 3;
  if (complete_fields < 15 || optical.frames_detected() < 15 ||
      frame_gate.forwarded() < 15 || runtime_stats.fused_rows == 0 ||
      assembler_stats.completed_fields < 15 || assembler_stats.field_start_rejections != 0 ||
      assembler_stats.row_order_rejections != 0 || assembler_stats.aborted_fields != 0 ||
      large_forward_gaps != 0 || input_a_gaps.large_gaps != 0 || input_b_gaps.large_gaps != 0 ||
      optical.frames_rejected() != 0 || optical.dropped() != 0 ||
      push_rejects_a != 0 || push_rejects_b != 0) return 4;
  return 0;
}
