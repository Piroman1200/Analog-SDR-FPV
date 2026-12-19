#include "fusion_frame_assembler.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace {
bool check(bool ok, const char *what) {
  if (!ok) std::cerr << "FAIL: " << what << '\n';
  return ok;
}

kp::fusion::FusionRuntimeResult row(int index, bool pal = false, uint64_t sequence = 7) {
  kp::fusion::FusionRuntimeResult r{};
  r.output = kp::fusion::FusionRuntimeOutput::Fused;
  r.width = 4;
  r.pal = pal;
  r.field_parity = 0;
  r.field_sequence = sequence;
  r.picture_row = index;
  r.input_generation = 2;
  r.decoder_generation = 3;
  r.source_time_seconds = 1.0 + index * 0.000064;
  return r;
}

bool field_strips_match_decoder_batching_and_timestamps() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  assembler.set_output_generation(9);
  std::array<uint32_t, 4> pixels{};
  bool identity_ok = true;
  std::vector<int> y0, y1;
  std::vector<kp::LineTimes> times;
  std::vector<std::vector<uint32_t>> snapshots;
  kp::FrameSink sink = [&](const kp::Frame &f) {
    identity_ok = identity_ok && f.identity_valid && f.field_sequence == 1 && f.field_parity == 0 &&
                  f.input_stream_generation == 2 && f.decoder_instance_generation == 9;
    y0.push_back(f.y0);
    y1.push_back(f.y1);
    times.push_back(f.times);
    const auto *p = reinterpret_cast<const uint32_t *>(f.data);
    snapshots.emplace_back(p, p + static_cast<size_t>(f.width) * f.height);
  };

  for (int i = 0; i < 32; ++i) {
    pixels.fill(0xff000000u | static_cast<uint32_t>(i + 1));
    if (!check(assembler.push(row(i), std::span<const uint32_t>(pixels), sink), "accept first strip row")) return false;
    if (!check(y0.empty() == (i < 31), "publish only after a complete 32-row strip")) return false;
  }
  if (!check(y0 == std::vector<int>{0} && y1 == std::vector<int>{64},
             "first strip covers 32 field rows / 64 display rows")) return false;
  if (!check(std::abs(times[0].t_first - 1.0) < 1e-12 &&
             std::abs(times[0].t_last - (1.0 + 31 * 0.000064)) < 1e-9,
             "strip timestamps span its first and last decoded rows")) return false;
  if (!check(snapshots[0][0] == 0xff000001u &&
             snapshots[0][4 * 30] == 0xff000010u &&
             snapshots[0][4 * 31] == 0xff000010u &&
             snapshots[0][4 * 62] == 0xff000020u &&
             snapshots[0][4 * 63] == 0xff000020u,
             "strip preserves ordered rows and line-doubles each row")) return false;

  for (int i = 32; i < 242; ++i) {
    pixels.fill(0xff000000u | static_cast<uint32_t>(i + 1));
    if (!check(assembler.push(row(i), std::span<const uint32_t>(pixels), sink), "accept remaining NTSC field rows")) return false;
  }
  if (!check(y0 == std::vector<int>{0, 64, 128, 192, 256, 320, 384, 448} &&
             y1 == std::vector<int>{64, 128, 192, 256, 320, 384, 448, 484},
             "strips are contiguous and final partial strip reaches frame bottom")) return false;
  if (!check(std::abs(times.back().t_first - (1.0 + 224 * 0.000064)) < 1e-9 &&
             std::abs(times.back().t_last - (1.0 + 241 * 0.000064)) < 1e-9,
             "final partial strip has correct first/last row timestamps")) return false;
  const auto &diag = assembler.diagnostics();
  if (!check(y0.size() == 8 && assembler.next_row() == 242,
             "NTSC field emits eight strips rather than one callback per row")) return false;
  return check(identity_ok, "assembled output preserves stable output-field identity across strips") &&
         check(diag.accepted_rows == 242 && diag.published_batches == 8 &&
               diag.completed_fields == 1 && diag.rejected_rows == 0,
               "assembly diagnostics count accepted rows, published strips and completed fields");
}

bool source_switches_keep_one_logical_field_contiguous() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  int calls = 0;
  std::vector<int> output_parities;
  kp::FrameSink sink = [&](const kp::Frame &frame) {
    ++calls;
    output_parities.push_back(frame.field_parity);
  };

  for (int i = 0; i < 242; ++i) {
    auto r = row(i, false, (i & 1) ? 501 : 101);
    // These are intentionally different: A and B own independent field counters,
    // decoder generations and local parity. Matching row order belongs to one output field.
    r.decoder_generation = (i & 1) ? 202 : 102;
    r.field_parity = (i & 1) ? 1 : 0;
    pixels.fill(0xff000000u | static_cast<uint32_t>(i + 1));
    if (!check(assembler.push(r, std::span<const uint32_t>(pixels), sink), "accept row across A/B source switch")) return false;
  }
  if (!check(calls == 8, "source-local identity changes do not tear a field")) return false;
  if (!check(std::all_of(output_parities.begin(), output_parities.end(),
                         [](int parity) { return parity == 0; }),
             "the output field retains parity from its first strip across A/B switches")) return false;

  auto next = row(0, false, 777);
  next.field_parity = 1;
  next.decoder_generation = 303;
  if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink), "accept next opposite-parity field")) return false;
  next.picture_row = 1;
  next.field_sequence = 778;
  next.decoder_generation = 404;
  return check(assembler.push(next, std::span<const uint32_t>(pixels), sink),
               "continue next field across independent decoder identity");
}

bool mid_field_acquisition_and_identity_changes_recover_without_mixing() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  std::vector<std::vector<uint32_t>> snapshots;
  kp::FrameSink sink = [&](const kp::Frame &f) {
    const auto *p = reinterpret_cast<const uint32_t *>(f.data);
    snapshots.emplace_back(p, p + static_cast<size_t>(f.width) * f.height);
  };

  pixels.fill(0xff111111u);
  if (!check(assembler.push(row(5), std::span<const uint32_t>(pixels), sink), "start acquisition at a mid-field row")) return false;
  if (!check(assembler.next_row() == 6 && assembler.diagnostics().filled_rows == 5,
             "seed the missing field prefix from the first valid row")) return false;
  if (!check(assembler.diagnostics().field_start_rejections == 0,
             "mid-field acquisition is not rejected")) return false;
  for (int i = 6; i < 242; ++i) {
    pixels.fill(0xff000000u | static_cast<uint32_t>(i));
    if (!check(assembler.push(row(i), std::span<const uint32_t>(pixels), sink), "finish field after mid-field acquisition")) return false;
  }
  if (!check(assembler.diagnostics().completed_fields == 1 && snapshots.size() == 8,
             "a complete field is published after mid-field acquisition")) return false;
  if (!check(snapshots.front()[0] == 0xff111111u && snapshots.front()[4 * 10] == 0xff111111u,
             "unseen prefix contains only the new field's first row, never old-field pixels")) return false;

  auto next = row(7, false, 8);
  next.field_parity = 1;
  pixels.fill(0xff222222u);
  if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink),
             "accept a parity/field identity transition that arrives mid-field")) return false;
  if (!check(assembler.next_row() == 8 && assembler.diagnostics().aborted_fields == 0,
             "completed previous field is not counted as an abort")) return false;
  if (!check(assembler.diagnostics().filled_rows == 12,
             "parity transition seeds its own seven-row prefix")) return false;

  // A shared input-generation transition can also happen between rows. The new
  // generation must replace the partial field, not inherit any of its pixels.
  next.picture_row = 8;
  next.input_generation++;
  pixels.fill(0xff222222u);
  if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink),
             "accept a new input generation at a mid-field row")) return false;
  if (!check(assembler.next_row() == 9 && assembler.diagnostics().aborted_fields == 1,
             "generation transition aborts the previous partial field")) return false;
  for (int i = 9; i < 32; ++i) {
    pixels.fill(0xff222222u);
    next.picture_row = i;
    if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink),
               "continue the new generation after its mid-field start")) return false;
  }
  return check(snapshots.back()[4 * 12] == 0xff222222u,
               "generation transition prefix contains only new-generation pixels");
}

bool early_clean_boundary_counts_the_previous_partial_field_as_aborted() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  kp::FrameSink sink = [](const kp::Frame &) {};
  auto first = row(0);
  if (!check(assembler.push(first, std::span<const uint32_t>(pixels), sink), "start first field")) return false;
  auto next = row(0);
  next.field_parity = 1;
  if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink), "accept next field at clean row-zero boundary")) return false;
  if (!check(assembler.diagnostics().aborted_fields == 1 &&
             assembler.diagnostics().active_rows == 1 && !assembler.diagnostics().waiting_for_row_zero,
             "count the incomplete prior field as aborted while starting the new field")) return false;
  next.picture_row = 1;
  return check(assembler.push(next, std::span<const uint32_t>(pixels), sink) &&
               assembler.diagnostics().accepted_rows == 3 &&
               assembler.diagnostics().completed_fields == 0,
               "continue assembling the new field after the boundary");
}

bool malformed_row_aborts_partial_field_and_requires_clean_restart() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  kp::FrameSink sink = [](const kp::Frame &) {};
  if (!check(assembler.push(row(0), std::span<const uint32_t>(pixels), sink), "begin a field before malformed input")) return false;
  auto malformed = row(1);
  malformed.source_time_seconds = std::numeric_limits<double>::quiet_NaN();
  if (!check(!assembler.push(malformed, std::span<const uint32_t>(pixels), sink), "reject malformed row timestamp")) return false;
  if (!check(assembler.diagnostics().active_rows == 0 &&
             assembler.diagnostics().waiting_for_row_zero &&
             assembler.diagnostics().aborted_fields == 1,
             "malformed row aborts the partial field and clears active-row state")) return false;
  if (!check(!assembler.push(row(1), std::span<const uint32_t>(pixels), sink),
             "do not resume a field after malformed row")) return false;
  if (!check(assembler.push(row(0), std::span<const uint32_t>(pixels), sink),
             "resume only from the next clean row-zero boundary")) return false;
  const auto &diag = assembler.diagnostics();
  if (!check(diag.invalid_rows == 1 && diag.rejected_rows == 2 &&
             diag.aborted_fields == 1 && diag.active_rows == 1 && !diag.waiting_for_row_zero,
             "malformed-row diagnostics preserve rejection and restart accounting")) return false;
  assembler.reset();
  return check(assembler.diagnostics().aborted_fields == 2 &&
               assembler.diagnostics().active_rows == 0 &&
               assembler.diagnostics().waiting_for_row_zero,
               "reset aborts an active partial field and requires a clean row-zero restart");
}

bool pal_uses_full_height_and_nine_batched_strips() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  int calls = 0, height = 0, last_y0 = -1, last_y1 = -1;
  kp::FrameSink sink = [&](const kp::Frame &f) {
    ++calls;
    height = f.height;
    last_y0 = f.y0;
    last_y1 = f.y1;
  };
  for (int i = 0; i < 288; ++i) {
    if (!check(assembler.push(row(i, true), std::span<const uint32_t>(pixels), sink), "accept PAL field row")) return false;
  }
  return check(calls == 9 && height == 576 && last_y0 == 512 && last_y1 == 576,
               "PAL field emits nine strips and final strip reaches 576 lines");
}


bool smooth_lines_match_upper_and_lower_field_semantics() {
  std::array<uint32_t, 4> pixels{};
  std::vector<uint32_t> upper_rows;
  std::vector<int> upper_y0, upper_y1;
  kp::LineTimes upper_times{};
  kp::fusion::FusionFieldAssembler upper;
  upper.prepare(4);
  kp::FrameSink upper_sink = [&](const kp::Frame &f) {
    upper_y0.push_back(f.y0);
    upper_y1.push_back(f.y1);
    upper_times = f.times;
    const auto *p = reinterpret_cast<const uint32_t *>(f.data);
    upper_rows.assign(p, p + 4 * 3);
  };
  for (int i = 0; i <= 32; ++i) {
    auto r = row(i);
    r.field_parity = 1;  // upper field: own rows are even, interpolated rows are odd
    pixels.fill(i == 0 ? 0xff101010u : 0xff303030u);
    if (!check(upper.push(r, std::span<const uint32_t>(pixels), upper_sink, true, true),
               "accept upper smooth field row")) return false;
    if (i < 32 && !check(upper_y1.empty(), "upper smooth strip waits for its following row")) return false;
  }
  if (!check(upper_y0 == std::vector<int>{0} && upper_y1 == std::vector<int>{65},
             "upper smooth strip waits one extra row and ends at line 65")) return false;
  if (!check(upper_rows.size() == 12 && upper_rows[0] == 0xff101010u &&
             upper_rows[4] == 0xff202020u && upper_rows[8] == 0xff303030u,
             "upper field keeps its own even lines and interpolates the odd line")) return false;
  if (!check(std::abs(upper_times.t_first - 1.0) < 1e-12 &&
             std::abs(upper_times.t_last - (1.0 + 32 * 0.000064)) < 1e-9,
             "upper smooth strip timestamps include the interpolation support row")) return false;

  std::vector<uint32_t> lower_rows;
  std::vector<int> lower_y1;
  kp::fusion::FusionFieldAssembler lower;
  lower.prepare(4);
  kp::FrameSink lower_sink = [&](const kp::Frame &f) {
    lower_y1.push_back(f.y1);
    const auto *p = reinterpret_cast<const uint32_t *>(f.data);
    lower_rows.assign(p, p + 4 * 4);
  };
  for (int i = 0; i < 32; ++i) {
    auto r = row(i);
    r.field_parity = 0;  // lower field: own rows are odd, interpolated rows are even
    pixels.fill(i == 0 ? 0xff303030u : 0xff101010u);
    if (!check(lower.push(r, std::span<const uint32_t>(pixels), lower_sink, true, true),
               "accept lower smooth field row")) return false;
  }
  return check(lower_y1 == std::vector<int>{64} && lower_rows.size() == 16 &&
               lower_rows[0] == 0xff303030u && lower_rows[4] == 0xff303030u &&
               lower_rows[8] == 0xff202020u && lower_rows[12] == 0xff101010u,
               "lower field interpolates even lines and keeps its own odd lines");
}

bool backwards_source_timestamps_keep_video_but_invalidate_timing() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  int calls = 0;
  kp::LineTimes times{123.0, 456.0};
  kp::FrameSink sink = [&](const kp::Frame &f) {
    ++calls;
    times = f.times;
  };
  for (int i = 0; i < 242; ++i) {
    auto r = row(i);
    if (i == 0) r.source_time_seconds = 1.0;
    else if (i == 1) r.source_time_seconds = 1.1;
    else if (i == 2) r.source_time_seconds = 1.05;  // A/B fallback switched to an older arrival.
    else r.source_time_seconds = 1.05 + (i - 2) * 0.000064;
    if (!check(assembler.push(r, std::span<const uint32_t>(pixels), sink, false),
               "keep valid display rows despite interleaved A/B arrival-time reversal")) return false;
  }
  return check(calls == 1 && times.t_first == 0.0 && times.t_last == 0.0,
               "publish the complete video field with unknown LineTimes after timing becomes non-monotonic");
}

bool full_frame_mode_waits_for_complete_field() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  assembler.set_output_generation(9);
  std::array<uint32_t, 4> pixels{0xff010203u, 0xff040506u, 0xff070809u, 0xff0a0b0cu};
  int calls = 0, y0 = -1, y1 = -1;
  kp::LineTimes times{};
  bool identity_ok = false;
  kp::FrameSink sink = [&](const kp::Frame &f) {
    ++calls;
    y0 = f.y0;
    y1 = f.y1;
    times = f.times;
    identity_ok = f.identity_valid && f.field_sequence == 1 && f.field_parity == 0 &&
                  f.input_stream_generation == 2 && f.decoder_instance_generation == 9;
  };
  for (int i = 0; i < 241; ++i) {
    if (!check(assembler.push(row(i), std::span<const uint32_t>(pixels), sink, false), "accept row in full-frame mode")) return false;
    if (!check(calls == 0, "do not publish partial field in full-frame mode")) return false;
  }
  if (!check(assembler.push(row(241), std::span<const uint32_t>(pixels), sink, false), "complete full field")) return false;
  return check(identity_ok, "full-frame Fusion output preserves stable output identity") &&
         check(calls == 1 && y0 == 0 && y1 == 484 &&
               std::abs(times.t_first - 1.0) < 1e-12 &&
               std::abs(times.t_last - (1.0 + 241 * 0.000064)) < 1e-9,
               "publish one complete frame with first/last row timestamps");
}

bool small_gaps_are_filled_and_field_completes() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  int calls = 0;
  kp::FrameSink sink = [&](const kp::Frame &) { ++calls; };
  if (!check(assembler.push(row(0), std::span<const uint32_t>(pixels), sink), "start field before one-row gap")) return false;
  pixels.fill(0xff010101u);
  if (!check(assembler.push(row(2), std::span<const uint32_t>(pixels), sink), "fill one missing row")) return false;
  if (!check(assembler.diagnostics().filled_rows == 1 && assembler.next_row() == 3,
             "single-row gap is repeated and counted")) return false;
  for (int i = 3; i < 242; ++i) {
    pixels.fill(0xff000000u | static_cast<uint32_t>(i));
    if (!check(assembler.push(row(i), std::span<const uint32_t>(pixels), sink), "finish field after filled row")) return false;
  }
  return check(calls == 8 && assembler.diagnostics().completed_fields == 1 &&
               assembler.diagnostics().filled_rows == 1,
               "field completes normally after a one-row gap");
}

bool gap_above_threshold_still_aborts() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  kp::FrameSink sink = [](const kp::Frame &) {};
  if (!check(assembler.push(row(0), std::span<const uint32_t>(pixels), sink), "start field before large gap")) return false;
  if (!check(!assembler.push(row(5), std::span<const uint32_t>(pixels), sink), "reject four-row missing span")) return false;
  const auto &d = assembler.diagnostics();
  return check(d.aborted_fields == 1 && d.row_order_rejections == 1 &&
               d.gap_3_5 == 1 && d.last_gap_expected == 1 && d.last_gap_received == 5,
               "large gap abort records expected/received rows and histogram");
}


bool live_gap_limit_fills_32_rows_but_rejects_larger_gaps() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  assembler.set_max_gap_rows(32);
  std::array<uint32_t, 4> pixels{};
  int calls = 0;
  kp::FrameSink sink = [&](const kp::Frame &) { ++calls; };
  if (!check(assembler.push(row(0), std::span<const uint32_t>(pixels), sink), "start live field before 32-row gap")) return false;
  if (!check(assembler.push(row(33), std::span<const uint32_t>(pixels), sink), "fill a 32-row scheduling gap")) return false;
  if (!check(assembler.diagnostics().filled_rows == 32 && assembler.next_row() == 34,
             "32 missing rows are repeated from the last accepted row")) return false;
  for (int i = 34; i < 242; ++i) {
    if (!check(assembler.push(row(i), std::span<const uint32_t>(pixels), sink), "complete field after 32-row gap")) return false;
  }
  if (!check(calls == 8 && assembler.diagnostics().completed_fields == 1,
             "field completes after a bounded 32-row gap")) return false;

  kp::fusion::FusionFieldAssembler oversized;
  oversized.prepare(4);
  oversized.set_max_gap_rows(32);
  if (!check(oversized.push(row(0), std::span<const uint32_t>(pixels), sink), "start field before oversized gap")) return false;
  if (!check(!oversized.push(row(34), std::span<const uint32_t>(pixels), sink), "reject a 33-row missing span")) return false;
  const auto &d = oversized.diagnostics();
  return check(d.aborted_fields == 1 && d.row_order_rejections == 1 && d.waiting_for_row_zero,
               "gaps beyond the live limit still abort and require clean recovery");
}

bool pal_field_completes_with_nine_percent_missing_rows() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  int calls = 0;
  kp::FrameSink sink = [&](const kp::Frame &) { ++calls; };
  for (int i = 0; i < 288; ++i) {
    if (i > 0 && i % 11 == 0) continue;  // 26/288 rows missing, each gap is one row.
    pixels.fill(0xff000000u | static_cast<uint32_t>(i + 1));
    if (!check(assembler.push(row(i, true), std::span<const uint32_t>(pixels), sink),
               "complete PAL field with deterministic small row losses")) return false;
  }
  const auto &d = assembler.diagnostics();
  return check(d.completed_fields == 1 && d.filled_rows == 26 && calls == 9,
               "PAL field and strip batching survive approximately nine percent row loss");
}


bool pal_max_width_rows_copy_full_2880_byte_rows() {
  constexpr int width = 720;
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(width);
  std::vector<uint32_t> pixels(static_cast<size_t>(width), 0xff123456u);
  int calls = 0;
  int observed_width = 0;
  kp::FrameSink sink = [&](const kp::Frame &frame) {
    ++calls;
    observed_width = frame.width;
    const auto *output = reinterpret_cast<const uint32_t *>(frame.data);
    if (output[0] != 0xff123456u ||
        output[static_cast<size_t>(width) * 575u + width - 1] != 0xff123456u)
      observed_width = -1;
  };
  for (int i = 0; i < 288; ++i) {
    auto input = row(i, true);
    input.width = width;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, false),
               "accept full-width PAL row (2,880-byte copy)")) return false;
  }
  return check(calls == 1 && observed_width == width &&
               assembler.diagnostics().completed_fields == 1,
               "maximum-width PAL field copies and publishes within prepared capacities");
}


bool assembler_rejects_an_input_span_shorter_than_the_reported_width() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 3> short_row{};
  auto input = row(0);
  input.width = 4;
  kp::FrameSink sink = [](const kp::Frame &) {};
  if (!check(!assembler.push(input, std::span<const uint32_t>(short_row), sink),
             "reject an input span shorter than the declared row width")) return false;
  const auto &diag = assembler.diagnostics();
  return check(diag.invalid_rows == 1 && diag.rejected_rows == 1 &&
               diag.waiting_for_row_zero && assembler.next_row() == 0,
               "short input is rejected before the row copy begins");
}


bool same_parity_row_zero_recovers_after_a_missed_field() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  std::vector<uint64_t> output_fields;
  kp::FrameSink sink = [&](const kp::Frame &frame) {
    output_fields.push_back(frame.field_sequence);
  };

  // A field is interrupted after its first 41 rows.
  for (int i = 0; i < 41; ++i) {
    auto input = row(i, false, 7);
    input.source_time_seconds = 1.0 + i * 0.000064;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink),
               "accept partial first field")) return false;
  }

  // Ignore the already-published partial strip from the field that will be aborted.
  output_fields.clear();

  // The next usable output is the same parity because the intervening field was lost.
  // It comes from the other decoder, so its local field sequence cannot identify it;
  // the common output-arrival clock must recognize the elapsed field interval.
  auto next = row(0, false, 7);
  next.decoder_generation = 4;
  next.source_time_seconds = 1.034;
  if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink),
             "start a new same-parity field after the missed field")) return false;
  if (!check(assembler.next_row() == 1 && assembler.diagnostics().aborted_fields == 1,
             "same-parity restart aborts the incomplete old field and resets row order")) return false;

  for (int i = 1; i < 242; ++i) {
    auto input = row(i, false, 7);
    input.decoder_generation = 4;
    input.source_time_seconds = 1.034 + i * 0.000064;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink),
               "complete recovered same-parity field")) return false;
  }
  return check(assembler.diagnostics().completed_fields == 1 &&
               assembler.diagnostics().aborted_fields == 1 &&
               assembler.diagnostics().row_order_rejections == 0 &&
               output_fields.size() == 8 &&
               std::all_of(output_fields.begin(), output_fields.end(),
                           [](uint64_t sequence) { return sequence == 2; }),
               "same-parity recovery publishes a complete new output field without mixing old rows");
}

bool duplicate_rows_are_ignored_without_aborting_the_current_field() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{};
  kp::FrameSink sink = [](const kp::Frame &) {};
  if (!check(assembler.push(row(0), std::span<const uint32_t>(pixels), sink), "start a field")) return false;
  auto duplicate = row(0);
  duplicate.decoder_generation++;
  if (!check(!assembler.push(duplicate, std::span<const uint32_t>(pixels), sink),
             "ignore duplicate row zero from the replacement decoder")) return false;
  if (!check(assembler.push(row(1), std::span<const uint32_t>(pixels), sink),
             "continue the same field after the duplicate row")) return false;
  if (!check(assembler.next_row() == 2, "duplicate did not reset the expected output row")) return false;
  auto next = row(0);
  next.field_parity = 1;
  if (!check(assembler.push(next, std::span<const uint32_t>(pixels), sink),
             "recover at the next real field boundary")) return false;
  const auto &d = assembler.diagnostics();
  return check(d.row_order_rejections == 1 && d.field_start_rejections == 0 &&
               d.aborted_fields == 1 && !d.waiting_for_row_zero,
               "duplicate rows are dropped without discarding the active output field");
}


bool pal_max_width_smooth_deinterlace_stays_inside_preallocated_frame() {
  constexpr int width = 720;
  constexpr int height = 576;
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(width);
  std::vector<uint32_t> pixels(static_cast<size_t>(width));
  int calls = 0;
  bool valid = true;
  int final_y0 = -1, final_y1 = -1;
  kp::FrameSink sink = [&](const kp::Frame &frame) {
    ++calls;
    valid = valid && frame.width == width && frame.height == height &&
            frame.y0 >= 0 && frame.y1 > frame.y0 && frame.y1 <= height;
    if (frame.y1 == height) {
      final_y0 = frame.y0;
      final_y1 = frame.y1;
      const auto *out = reinterpret_cast<const uint32_t *>(frame.data);
      // Inspect both ends of the final PAL strip and the final row. This exercises the
      // 16-byte SIMD stores and the scalar edge paths at the maximum supported width.
      valid = valid && out[static_cast<size_t>(frame.y0) * width] != 0 &&
              out[static_cast<size_t>(height - 1) * width] != 0 &&
              out[static_cast<size_t>(height) * width - 1] != 0;
    }
  };

  for (int row_index = 0; row_index < 288; ++row_index) {
    const uint32_t value = 0xff000000u |
        (static_cast<uint32_t>((row_index * 37) & 0xff) << 16) |
        (static_cast<uint32_t>((row_index * 19) & 0xff) << 8) |
        static_cast<uint32_t>((row_index * 11) & 0xff);
    std::fill(pixels.begin(), pixels.end(), value);
    auto input = row(row_index, true);
    input.width = width;
    input.field_parity = 1;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, true, true),
               "accept maximum-width PAL row with smooth deinterlacing")) return false;
  }
  return check(calls == 9 && valid && final_y0 == 513 && final_y1 == height &&
               assembler.diagnostics().completed_fields == 1,
               "smooth PAL deinterlacing writes every strip through the final 720x576 pixel");
}

bool reset_reuse_and_standard_switch_keep_all_row_ranges_bounded() {
  constexpr int width = 720;
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(width);
  std::vector<uint32_t> pixels(static_cast<size_t>(width), 0xffabcdefu);
  int calls = 0;
  int last_width = 0, last_height = 0;
  kp::FrameSink sink = [&](const kp::Frame &frame) {
    ++calls;
    last_width = frame.width;
    last_height = frame.height;
    const auto *out = reinterpret_cast<const uint32_t *>(frame.data);
    if (out[0] != 0xffabcdefu ||
        out[static_cast<size_t>(frame.width) * frame.height - 1] != 0xffabcdefu)
      last_width = -1;
  };

  // Abort a partially assembled PAL field, then reuse the same preallocated storage
  // for NTSC and PAL. No prepare()/resize() is allowed on the producer hot path.
  for (int i = 0; i < 17; ++i) {
    auto input = row(i, true);
    input.width = width;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, false),
               "accept partial maximum-width PAL field before reset")) return false;
  }
  assembler.reset();
  if (!check(assembler.next_row() == 0 && assembler.diagnostics().waiting_for_row_zero,
             "reset clears the partial field and requires a clean boundary")) return false;

  auto first_ntsc = row(0, false, 8);
  first_ntsc.width = width;
  if (!check(assembler.push(first_ntsc, std::span<const uint32_t>(pixels), sink, false),
             "restart at NTSC row zero using existing maximum-size buffers")) return false;
  for (int i = 1; i < 242; ++i) {
    auto input = row(i, false, 8);
    input.width = width;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, false),
               "complete NTSC field after reset")) return false;
  }
  if (!check(calls == 1 && last_width == width && last_height == 484,
             "NTSC frame stays within the prepared 720x576 allocation")) return false;

  for (int i = 0; i < 288; ++i) {
    auto input = row(i, true, 9);
    input.width = width;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, false),
               "complete PAL field after NTSC reuse")) return false;
  }
  return check(calls == 2 && last_width == width && last_height == 576 &&
               assembler.diagnostics().completed_fields == 2,
               "PAL reuse reaches the final pixel without exceeding prepared capacity");
}

bool rejects_width_and_row_boundaries_before_copy() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(720);
  std::array<uint32_t, 720> pixels{};
  kp::FrameSink sink = [](const kp::Frame &) {};

  auto invalid_width = row(0);
  invalid_width.width = 721;
  if (!check(!assembler.push(invalid_width, std::span<const uint32_t>(pixels), sink),
             "reject width above the configured maximum")) return false;

  auto invalid_row = row(242);
  if (!check(!assembler.push(invalid_row, std::span<const uint32_t>(pixels), sink),
             "reject NTSC row equal to the field height")) return false;

  auto invalid_pal_row = row(288, true);
  if (!check(!assembler.push(invalid_pal_row, std::span<const uint32_t>(pixels), sink),
             "reject PAL row equal to the field height")) return false;

  auto short_source = row(0);
  short_source.width = 720;
  if (!check(!assembler.push(short_source, std::span<const uint32_t>(pixels.data(), 719), sink),
             "reject a source span one pixel short of a full row")) return false;

  const auto &d = assembler.diagnostics();
  return check(d.invalid_rows == 4 && d.rejected_rows == 4 &&
               d.waiting_for_row_zero && assembler.next_row() == 0,
               "all malformed boundaries are rejected before changing assembler row state");
}


bool sink_exceptions_are_contained_at_the_fusion_worker_boundary() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(4);
  std::array<uint32_t, 4> pixels{0xff123456u, 0xff123456u, 0xff123456u, 0xff123456u};
  int calls = 0;
  kp::FrameSink sink = [&](const kp::Frame &) {
    ++calls;
    throw std::runtime_error("synthetic renderer failure");
  };
  for (int i = 0; i < 32; ++i) {
    const bool accepted = assembler.push(row(i), std::span<const uint32_t>(pixels), sink);
    if (i < 31 && !check(accepted, "rows before publication remain accepted")) return false;
    if (i == 31 && !check(!accepted, "renderer exception is converted into a rejected row")) return false;
  }
  return check(calls == 1 && assembler.next_row() == 0 &&
               assembler.diagnostics().rejected_rows == 1 &&
               assembler.diagnostics().waiting_for_row_zero,
               "a throwing FrameSink cannot unwind through or terminate the Fusion worker");
}

bool changing_row_widths_between_fields_reuses_only_valid_ranges() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare(720);
  std::array<uint32_t, 720> pixels{};
  int calls = 0;
  bool valid = true;
  kp::FrameSink sink = [&](const kp::Frame &frame) {
    ++calls;
    valid = valid && frame.width > 0 && frame.width <= 720 &&
            frame.height > 0 && frame.height <= 576 &&
            frame.y0 >= 0 && frame.y1 <= frame.height;
  };
  for (int i = 0; i < 288; ++i) {
    auto input = row(i, true);
    input.width = 720;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, false),
               "complete maximum-width PAL field")) return false;
  }
  for (int i = 0; i < 242; ++i) {
    auto input = row(i, false, 8);
    input.width = 352;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels.data(), 352), sink, false),
               "complete narrower NTSC field after PAL")) return false;
  }
  for (int i = 0; i < 288; ++i) {
    auto input = row(i, true, 9);
    input.width = 720;
    if (!check(assembler.push(input, std::span<const uint32_t>(pixels), sink, false),
               "complete maximum-width PAL field after narrow NTSC")) return false;
  }
  return check(valid && calls == 3 && assembler.diagnostics().completed_fields == 3,
               "PAL/NTSC width changes cannot produce stale or out-of-range row destinations");
}

}  // namespace

int main() {
  if (!field_strips_match_decoder_batching_and_timestamps() ||
      !source_switches_keep_one_logical_field_contiguous() ||
      !mid_field_acquisition_and_identity_changes_recover_without_mixing() ||
      !early_clean_boundary_counts_the_previous_partial_field_as_aborted() ||
      !malformed_row_aborts_partial_field_and_requires_clean_restart() ||
      !pal_uses_full_height_and_nine_batched_strips() ||
      !smooth_lines_match_upper_and_lower_field_semantics() ||
      !backwards_source_timestamps_keep_video_but_invalidate_timing() ||
      !full_frame_mode_waits_for_complete_field() ||
      !small_gaps_are_filled_and_field_completes() ||
      !gap_above_threshold_still_aborts() ||
      !live_gap_limit_fills_32_rows_but_rejects_larger_gaps() ||
      !pal_field_completes_with_nine_percent_missing_rows() ||
      !assembler_rejects_an_input_span_shorter_than_the_reported_width() ||
      !same_parity_row_zero_recovers_after_a_missed_field() ||
      !duplicate_rows_are_ignored_without_aborting_the_current_field() ||
      !pal_max_width_rows_copy_full_2880_byte_rows() ||
      !pal_max_width_smooth_deinterlace_stays_inside_preallocated_frame() ||
      !reset_reuse_and_standard_switch_keep_all_row_ranges_bounded() ||
      !rejects_width_and_row_boundaries_before_copy() ||
      !sink_exceptions_are_contained_at_the_fusion_worker_boundary() ||
      !changing_row_widths_between_fields_reuses_only_valid_ranges()) return 1;
  std::cout << "Fusion frame assembler tests passed\n";
  return 0;
}
