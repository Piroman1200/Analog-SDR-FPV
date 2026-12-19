#include "fusion_line_runtime.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>

namespace {
bool check(bool value, const char *message) {
  if (!value) std::cerr << "FAIL: " << message << '\n';
  return value;
}

kp::CompletedLine line(std::array<uint32_t, 720> &pixels, double source_time,
                       double completion_time, int row, uint64_t input_generation = 1, bool pal = false) {
  kp::CompletedLine out{};
  out.pixels = pixels.data();
  out.width = static_cast<int>(pixels.size());
  out.pal = pal;
  out.field_parity = 0;
  out.picture_row = row;
  out.identity_valid = true;
  out.input_stream_generation = input_generation;
  out.decoder_instance_generation = 1;
  out.source_line_time_estimate = source_time;
  out.row_completion_time_estimate = completion_time;
  out.source_line_time_valid = true;
  out.row_completion_time_valid = true;
  out.samples_valid = true;
  out.hsync_locked = true;
  return out;
}

bool test_generation_guarded_queue_pop_rejects_restart_race() {
  kp::FusionLineQueue<4> queue;
  std::array<uint32_t, 720> pixels{};
  pixels.fill(0x00112233u);
  const auto first = line(pixels, 10.0, 10.0002, 1, 1);
  if (!check(queue.push(first, 10.0002), "enqueue first generation row")) return false;
  const uint64_t old_epoch = queue.generation_epoch();

  // The producer observes a restart while the consumer still holds the old front row.
  const auto restarted = line(pixels, 0.0, 0.0002, 0, 2);
  if (!check(queue.push(restarted, 10.001), "enqueue restarted generation row")) return false;
  if (!check(queue.generation_epoch() != old_epoch, "restart advances the queue generation epoch")) return false;
  if (!check(!queue.pop_if_generation_epoch(old_epoch),
             "consumer cannot release a row across a producer generation change")) return false;
  if (!check(queue.size() == 2, "failed guarded pop leaves queue ownership to generation recovery")) return false;

  // The consumer's normal epoch-change recovery flushes the old front before accepting
  // rows tagged with the new generation.
  queue.clear_consumer();
  const auto current = line(pixels, 0.0003, 0.0005, 1, 2);
  if (!check(queue.push(current, 10.0013), "enqueue current generation row")) return false;
  const uint64_t current_epoch = queue.generation_epoch();
  if (!check(queue.pop_if_generation_epoch(current_epoch),
             "stable generation permits a normal queue pop")) return false;
  return check(queue.size() == 0, "stable guarded pop consumes exactly one current row");
}

bool test_wait_then_single_source_fallback() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> pixels{};
  pixels.fill(0x00112233u);
  std::array<uint32_t, 720> output{};
  if (!check(runtime.push_b(line(pixels, 0.001, 0.0012, 0), 0.0012), "enqueue B line")) return false;

  auto early = runtime.process(0.002, output);
  if (!check(early.output == kp::fusion::FusionRuntimeOutput::None,
             "wait briefly for the other channel")) return false;

  if (!check(runtime.diagnostics().idle_need_more_polls == 1 &&
             runtime.diagnostics().no_output_rows == 0,
             "idle NeedMore polling is not reported as a lost video row")) return false;

  auto late = runtime.process(0.005, output);
  if (!check(late.output == kp::fusion::FusionRuntimeOutput::SingleB,
             "fallback to B after bounded pairing wait")) return false;
  if (!check(late.width == 720 && output[0] == pixels[0],
             "fallback copies complete source row")) return false;
  const auto &diag = runtime.diagnostics();
  if (!check(diag.fallback_b_rows == 1, "B fallback is counted")) return false;
  if (!check(diag.fallback_b_pixels == 720, "B fallback contributes its full output row width")) return false;
  if (!check(diag.window_b_pixels == 720, "B fallback appears in the live contribution window")) return false;
  if (!check(diag.fallback_wait_expiries == 1, "bounded wait expiry is counted")) return false;
  if (!check(std::abs(diag.last_clock_offset_s - 0.001) < 1e-12 &&
             std::abs(diag.last_clock_uncertainty_s - 0.0001) < 1e-12,
             "active clock calibration is exposed")) return false;
  runtime.process(1.2, output);  // no new row; the previous one-second sample must expire
  if (!check(runtime.diagnostics().window_b_pixels == 0,
             "stale source contribution expires after the one-second window")) return false;
  return true;
}

bool test_fallback_keeps_one_source_for_the_remaining_field() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  a.fill(0x00112233u); b.fill(0x00445566u);
  if (!check(runtime.push_a(line(a, 1.0, 1.0002, 0), 1.0002), "enqueue A row zero")) return false;
  auto first = runtime.process(1.005, output);
  if (!check(first.output == kp::fusion::FusionRuntimeOutput::SingleA && output[0] == a[0],
             "initial fallback chooses A at row zero")) return false;
  if (!check(runtime.push_a(line(a, 1.025, 1.0252, 1), 1.0252), "enqueue A row one")) return false;
  if (!check(runtime.push_b(line(b, 1.0251, 1.0254, 0), 1.0254), "enqueue B duplicate row zero")) return false;
  if (!check(runtime.push_b(line(b, 1.0501, 1.0504, 1), 1.0504), "enqueue B competing row one")) return false;
  auto second = runtime.process(1.055, output);
  if (!check(second.output == kp::fusion::FusionRuntimeOutput::SingleA &&
             second.picture_row == 1 && output[0] == a[0],
             "fallback continues with A at the exact next row")) return false;
  return check(runtime.diagnostics().fallback_a_rows == 2 &&
               runtime.diagnostics().fallback_b_rows == 0,
               "one fallback field never alternates between independent decoder lanes");
}

bool test_fallback_can_change_lane_only_at_the_exact_next_row() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  a.fill(0x00112233u); b.fill(0x00445566u);
  if (!check(runtime.push_a(line(a, 2.0, 2.0002, 0), 2.0002), "enqueue A row zero")) return false;
  auto first = runtime.process(2.005, output);
  if (!check(first.output == kp::fusion::FusionRuntimeOutput::SingleA, "start output field on A")) return false;
  if (!check(runtime.push_b(line(b, 2.025, 2.0252, 1), 2.0252), "enqueue B at expected row")) return false;
  auto next = runtime.process(2.030, output);
  return check(next.output == kp::fusion::FusionRuntimeOutput::SingleB &&
               next.picture_row == 1 && output[0] == b[0] &&
               runtime.diagnostics().fallback_a_rows == 1 &&
               runtime.diagnostics().fallback_b_rows == 1,
               "lane takeover is allowed when and only when the alternate row is contiguous");
}

bool test_fallback_accepts_small_gap_for_assembler_reconstruction() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  a.fill(0x00112233u);
  b.fill(0x00445566u);
  if (!check(runtime.push_a(line(a, 4.0, 4.0002, 0), 4.0002), "enqueue row zero")) return false;
  auto first = runtime.process(4.005, output);
  if (!check(first.output == kp::fusion::FusionRuntimeOutput::SingleA && first.picture_row == 0,
             "start output field")) return false;
  if (!check(runtime.push_a(line(a, 4.025, 4.0252, 1), 4.0252), "enqueue row one")) return false;
  auto second = runtime.process(4.030, output);
  if (!check(second.output == kp::fusion::FusionRuntimeOutput::SingleA && second.picture_row == 1,
             "continue output field")) return false;

  if (!check(runtime.push_a(line(a, 4.050, 4.0502, 3), 4.0502), "enqueue row three after one-row gap")) return false;
  auto after_gap = runtime.process(4.055, output);
  if (!check(after_gap.output == kp::fusion::FusionRuntimeOutput::SingleA &&
             after_gap.picture_row == 3,
             "pass a bounded forward gap to the assembler for reconstruction")) return false;

  if (!check(runtime.push_b(line(b, 4.075, 4.0752, 4), 4.0752), "enqueue alternate lane row four")) return false;
  auto switched = runtime.process(4.080, output);
  return check(switched.output == kp::fusion::FusionRuntimeOutput::SingleB &&
               switched.picture_row == 4 && output[0] == b[0] &&
               runtime.diagnostics().fallback_a_rows == 3 &&
               runtime.diagnostics().fallback_b_rows == 1,
               "small row gap does not prevent contiguous A/B fallback continuation");
}

bool test_fallback_recovers_after_missing_row_at_next_field_boundary() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  a.fill(0x00112233u); b.fill(0x00445566u);
  if (!check(runtime.push_a(line(a, 3.0, 3.0002, 0), 3.0002), "enqueue first field row zero")) return false;
  auto first = runtime.process(3.005, output);
  if (!check(first.output == kp::fusion::FusionRuntimeOutput::SingleA && first.picture_row == 0,
             "start fallback field on A")) return false;
  if (!check(runtime.push_a(line(a, 3.025, 3.0252, 1), 3.0252), "enqueue first field row one")) return false;
  auto second = runtime.process(3.030, output);
  if (!check(second.output == kp::fusion::FusionRuntimeOutput::SingleA && second.picture_row == 1,
             "continue fallback field through row one")) return false;

  // A jumps over more than the bounded reconstruction window. The runtime must not
  // publish that row into the incomplete field; it should restart at the next row zero.
  if (!check(runtime.push_a(line(a, 3.050, 3.0502, 40), 3.0502), "enqueue row beyond gap limit")) return false;
  auto gap = runtime.process(3.060, output);
  if (!check(gap.output == kp::fusion::FusionRuntimeOutput::None,
             "a skipped row is never emitted into the incomplete field")) return false;

  auto next_zero = line(b, 3.075, 3.0752, 0);
  next_zero.field_parity = 1;
  if (!check(runtime.push_b(next_zero, 3.0752), "enqueue next field row zero on B")) return false;
  auto recovered = runtime.process(3.080, output);
  if (!check(recovered.output == kp::fusion::FusionRuntimeOutput::SingleB &&
             recovered.picture_row == 0 && recovered.field_parity == 1 && output[0] == b[0],
             "recovery starts on the next clean field boundary")) return false;

  auto next_one = line(b, 3.100, 3.1002, 1);
  next_one.field_parity = 1;
  if (!check(runtime.push_b(next_one, 3.1002), "enqueue recovered field row one")) return false;
  auto continued = runtime.process(3.105, output);
  return check(continued.output == kp::fusion::FusionRuntimeOutput::SingleB &&
               continued.picture_row == 1 && continued.field_parity == 1 &&
               runtime.diagnostics().fallback_b_rows == 2,
               "fallback resumes contiguous output after row-zero recovery");
}

bool test_pair_registration_rejection_falls_back_to_freshest_source() {
  kp::fusion::FusionLineRuntime runtime({0.0001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  // Flat rows deliberately make horizontal registration ambiguous; the runtime must not
  // publish a fused row and must instead preserve the freshest eligible source unchanged.
  a.fill(0x00707070u);
  b.fill(0x00909090u);
  if (!check(runtime.push_a(line(a, 20.0, 20.0002, 0), 20.0002), "enqueue A row")) return false;
  if (!check(runtime.push_b(line(b, 20.0001, 20.0004, 0), 20.0004), "enqueue B row")) return false;
  const auto result = runtime.process(20.002, output);
  if (!check(result.output == kp::fusion::FusionRuntimeOutput::SingleB,
             "registration rejection selects freshest valid row")) return false;
  if (!check(result.width == 720 && output[0] == b[0],
             "fallback row is copied without blending")) return false;
  if (!check(std::abs(result.source_time_seconds - 20.0004) < 1e-9,
             "registration fallback uses the selected row host-arrival timestamp")) return false;
  const auto &diag = runtime.diagnostics();
  if (!check(diag.registration_rejections == 1 && diag.registration_fallbacks == 1,
             "registration rejection and fallback are diagnosed")) return false;
  if (!check(!diag.last_registration_valid,
             "failed registration is exposed in runtime diagnostics")) return false;
  if (!check(std::abs(diag.last_pair_skew_s) < 1e-12 &&
             std::abs(diag.last_pair_age_a_s - 0.0018) < 1e-9 &&
             std::abs(diag.last_pair_age_b_s - 0.0016) < 1e-9,
             "pair skew and both completion ages are retained")) return false;
  return true;
}

bool test_successful_pair_reports_registration_confidence() {
  kp::fusion::FusionLineRuntime runtime({0.0001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  uint32_t state = 0x12345678u;
  for (auto &pixel : a) {
    state = state * 1664525u + 1013904223u;
    const uint32_t y = (state >> 24) & 0xffu;
    pixel = 0xff000000u | (y << 16) | (y << 8) | y;
  }
  b = a;
  auto row_a = line(a, 20.0, 20.0002, 3);
  auto row_b = line(b, 20.0001, 20.0003, 3);
  row_a.colour_valid = true;
  row_b.colour_valid = true;
  if (!check(runtime.push_a(row_a, 20.0002), "enqueue textured A row")) return false;
  if (!check(runtime.push_b(row_b, 20.0003), "enqueue textured B row")) return false;
  const auto result = runtime.process(20.002, output);
  const auto &diag = runtime.diagnostics();
  if (!check(diag.last_registration_valid,
             "successful line registration is retained in diagnostics")) return false;
  if (!check(std::isfinite(diag.last_registration_confidence) &&
             diag.last_registration_confidence > 0.0f,
             "registration confidence is exposed")) return false;
  if (!check(std::isfinite(diag.last_registration_error),
             "registration error is exposed")) return false;
  if (!check(result.output == kp::fusion::FusionRuntimeOutput::Fused,
             "textured corresponding rows fuse successfully")) return false;
  if (!check(diag.fused_a_pixels + diag.fused_b_pixels == static_cast<uint64_t>(result.width),
             "fused contribution counts include overlap selection and A-owned margins")) return false;
  if (!check(diag.window_a_pixels + diag.window_b_pixels == static_cast<uint64_t>(result.width),
             "live A/B contribution window accounts for every emitted pixel exactly once")) return false;
  if (!check(diag.window_quality_a_samples == 1 && diag.window_quality_b_samples == 1 &&
             diag.window_quality_gain_samples == 1,
             "paired rows populate independent A/B quality and quality-gain samples")) return false;
  if (!check(diag.window_both_usable_samples == 1,
             "each paired-row attempt contributes to the both-usable denominator")) return false;
  return check(std::abs(result.source_time_seconds - 20.0003) < 1e-9,
               "fused frame timestamp uses common host callback-arrival time");
}

bool test_stale_and_future_rows_never_fallback() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> pixels{}, output{};
  pixels.fill(0x00445566u);
  if (!check(runtime.push_b(line(pixels, 30.0, 30.0002, 0), 30.0002), "enqueue stale test row")) return false;
  const auto stale = runtime.process(31.0, output);
  if (!check(stale.output == kp::fusion::FusionRuntimeOutput::None,
             "stale row is rejected")) return false;
  if (!check(runtime.queue_depth_b() == 0,
             "expired row is evicted so it cannot pin newer rows")) return false;
  if (!check(runtime.push_b(line(pixels, 32.0, 32.0002, 1), 32.0002), "enqueue future test row")) return false;
  const auto future = runtime.process(31.0, output);
  return check(future.output == kp::fusion::FusionRuntimeOutput::None,
               "future row is rejected");
}

bool test_live_clock_acquisition_consumes_matching_rows_in_lockstep() {
  for (int standard = 0; standard < 2; ++standard) {
    const bool pal = standard == 1;
    kp::fusion::FusionLineRuntime runtime({});
    std::array<uint32_t, 720> a{}, b{}, output{};
    uint32_t state = 0x12345678u;
    for (auto &pixel : a) {
      state = state * 1664525u + 1013904223u;
      const uint32_t y = (state >> 24) & 0xffu;
      pixel = 0xff000000u | (y << 16) | (y << 8) | y;
    }
    b = a;

    double now = 10.0;
    for (int i = 0; i < 11; ++i) {
      const double source_a = 100.0 + i * 0.025;
      const double source_b = source_a + 0.003 + i * 0.025 * 150e-6;
      // Deterministic callback jitter is deliberately independent of the receiver-local
      // source clocks. One A row is dropped; the runtime must resynchronise by row identity.
      const double base_arrival = 10.0 + i * 0.025;
      const double arrival_a = base_arrival + ((i * 7) % 5 - 2) * 0.00005;
      const double arrival_b = base_arrival + 0.0001 + ((i * 3) % 5 - 2) * 0.00007;
      if (i != 4 &&
          !check(runtime.push_a(line(a, source_a, source_a + 0.0002, i, 1, pal), arrival_a),
                 "enqueue jittered A acquisition row")) return false;
      if (!check(runtime.push_b(line(b, source_b, source_b + 0.0002, i, 1, pal), arrival_b),
                 "enqueue jittered B acquisition row")) return false;

      now = (i == 4 ? arrival_b : std::max(arrival_a, arrival_b)) + 0.001;
      const auto result = runtime.process(now, output);
      if (!check(result.output == kp::fusion::FusionRuntimeOutput::SingleA ||
                 result.output == kp::fusion::FusionRuntimeOutput::SingleB ||
                 result.output == kp::fusion::FusionRuntimeOutput::Fused,
                 "jittered/missing-row input produces safe output")) return false;
      if (!check(runtime.queue_depth_a() <= 8 && runtime.queue_depth_b() <= 8,
                 "unmatched rows remain bounded during clock acquisition")) return false;
    }

    const auto lock = runtime.clock_lock_status(now);
    if (!check(lock.state == kp::FusionClockLockState::Locked,
               pal ? "PAL rows acquire relative source-clock lock" : "NTSC rows acquire relative source-clock lock")) return false;
    if (!check(runtime.diagnostics().clock_observations >= 8,
               "clock fit receives enough independent row observations")) return false;
    if (!check(runtime.diagnostics().fused_rows > 0,
               "rows fuse after relative clock mapping becomes valid")) return false;
  }
  return true;
}

bool test_live_clock_acquisition_drains_not_yet_locked_matching_rows() {
  kp::fusion::FusionLineRuntime runtime({});
  std::array<uint32_t, 720> a{}, b{}, output{};
  auto row_a = line(a, 100.0, 100.0002, 7);
  auto row_b = line(b, 100.003, 100.0032, 7);
  row_a.hsync_locked = false;
  row_b.hsync_locked = false;
  if (!check(runtime.push_a(row_a, 70.0002), "enqueue unlocked A acquisition row")) return false;
  if (!check(runtime.push_b(row_b, 70.0003), "enqueue unlocked B acquisition row")) return false;
  const auto result = runtime.process(70.001, output);
  if (!check(result.output == kp::fusion::FusionRuntimeOutput::None,
             "unlocked matching rows are not published")) return false;
  if (!check(runtime.queue_depth_a() == 0 && runtime.queue_depth_b() == 0,
             "unlocked matching rows are consumed so they cannot pin both queues")) return false;
  return check(runtime.diagnostics().clock_observations == 0 &&
               runtime.diagnostics().clock_rejections == 1 &&
               runtime.diagnostics().ineligible_source_consumes == 1 &&
               runtime.diagnostics().lost_rows == 1 &&
               runtime.diagnostics().no_output_rows == 1,
               "unlocked matching rows are diagnosed as real ineligible-source row loss");
}

bool test_unlocked_live_clock_uses_b_fallback() {
  kp::fusion::FusionLineRuntime runtime({});
  std::array<uint32_t, 720> pixels{}, output{};
  pixels.fill(0x00334455u);
  if (!check(runtime.push_b(line(pixels, 50.0, 50.0002, 0), 50.0002),
             "enqueue B row while live clock lock is acquiring")) return false;
  const auto result = runtime.process(50.005, output);
  if (!check(result.output == kp::fusion::FusionRuntimeOutput::SingleB,
             "B remains available as the safe source before clock lock")) return false;
  if (!check(result.width == 720 && output[0] == pixels[0],
             "unlocked fallback copies B without modifying it")) return false;
  return check(runtime.diagnostics().fallback_b_rows == 1,
               "unlocked B fallback is counted");
}

bool test_missing_host_arrival_rejects_unmapped_a_fallback() {
  kp::fusion::FusionLineRuntime runtime({0.0, 0.0, 0.0, 0.0, false});
  std::array<uint32_t, 720> pixels{}, output{};
  pixels.fill(0x00010203u);
  if (!check(runtime.push_a(line(pixels, 40.0, 40.0002, 0)), "enqueue A row")) return false;
  const auto result = runtime.process(40.010, output);
  return check(result.output == kp::fusion::FusionRuntimeOutput::None,
               "A without a host-arrival timestamp is not published as a safe fallback");
}

bool test_a_fallback_uses_host_arrival_not_source_clock() {
  kp::fusion::FusionLineRuntime runtime({});
  std::array<uint32_t, 720> pixels{}, output{};
  pixels.fill(0x00040506u);
  if (!check(runtime.push_a(line(pixels, 1600.0, 1600.0002, 0), 60.0002), "enqueue A row for shared clock")) return false;
  const auto early = runtime.process(60.001, output);
  if (!check(early.output == kp::fusion::FusionRuntimeOutput::None &&
             runtime.queue_depth_a() == 1,
             "A is retained briefly while the matching B callback is pending")) return false;
  const auto late = runtime.process(60.005, output);
  if (!check(late.output == kp::fusion::FusionRuntimeOutput::SingleA,
             "A becomes eligible after the bounded wait using callback arrival time")) return false;
  return check(late.width == 720 && output[0] == pixels[0] &&
               std::abs(late.source_time_seconds - 60.0002) < 1e-9 &&
               runtime.diagnostics().fallback_a_rows == 1 &&
               runtime.diagnostics().fallback_a_pixels == 720 &&
               runtime.diagnostics().window_a_pixels == 720,
               "A fallback is copied, host-timestamped and counted in the live window");
}
bool test_thirty_minute_mixed_fusion_and_fallback_soak_stays_bounded() {
  kp::fusion::FusionLineRuntime runtime({0.0001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> pixels{}, output{};
  uint32_t state = 0x12345678u;
  for (auto &pixel : pixels) {
    state = state * 1664525u + 1013904223u;
    const uint32_t y = (state >> 24) & 0xffu;
    pixel = 0xff000000u | (y << 16) | (y << 8) | y;
  }
  constexpr int rows = 60 * 60 * 30;  // 30 minutes at 60 completed rows/s
  constexpr int minute_rows = 60 * 60; // one minute of 60 completed-row events/s
  constexpr int fusion_burst_rows = 60; // exercise one second of paired fusion each minute
  constexpr double row_period = 1.0 / 60.0;
  double arrival = 100.0;
  uint64_t fused = 0, fallback = 0;
  for (int i = 0; i < rows; ++i) {
    const double source_a = 500.0 + i * row_period;
    const bool paired = (i % minute_rows) < fusion_burst_rows;
    const int picture_row = i % 242;
    const int field_parity = (i / 242) % 2;
    auto a = line(pixels, source_a, source_a + 0.0002, picture_row);
    a.field_parity = field_parity;
    a.colour_valid = true;
    if (!runtime.push_a(a, arrival)) return check(false, "soak A enqueue remains bounded");
    if (paired) {
      auto b = line(pixels, source_a + 0.0001, source_a + 0.0003, picture_row);
      b.field_parity = field_parity;
      b.colour_valid = true;
      if (!runtime.push_b(b, arrival + 0.0001))
        return check(false, "soak B enqueue remains bounded");
    }
    const auto result = runtime.process(arrival + 0.004, output);
    if (paired) {
      if (result.output != kp::fusion::FusionRuntimeOutput::Fused ||
          result.picture_row != picture_row || output[0] != pixels[0])
        return check(false, "soak emits the expected registered fused row");
      ++fused;
    } else {
      if (result.output != kp::fusion::FusionRuntimeOutput::SingleA ||
          result.picture_row != picture_row || output[0] != pixels[0])
        return check(false, "soak emits the expected fresh A fallback row");
      ++fallback;
    }
    if (runtime.queue_depth_a() > kp::fusion::FusionLineRuntime::kQueueCapacity ||
        runtime.queue_depth_b() > kp::fusion::FusionLineRuntime::kQueueCapacity)
      return check(false, "soak queues remain within fixed capacity");
    arrival += row_period;
  }
  const auto &d = runtime.diagnostics();
  return check(d.fused_rows == fused && d.fallback_a_rows == fallback &&
               d.fallback_b_rows == 0 && d.stale_fallback_rejections == 0 &&
               fused > 0 && fallback > 0,
               "30-minute mixed fusion/fallback soak has no losses or stale-row rejects");
}

bool test_pal_ntsc_worker_pause_queue_pressure_and_timestamp_recovery() {
  constexpr std::size_t capacity = 128;
  std::array<uint32_t, 720> pixels{};
  pixels.fill(0xff123456u);

  // Decoder callbacks continue while the single Fusion consumer is descheduled.
  // Completed visible rows: PAL 288 * 50 fields/s; NTSC 242 * 59.94 fields/s.
  for (int standard = 0; standard < 2; ++standard) {
    const bool pal = standard == 0;
    const double line_rate = pal ? 288.0 * 50.0 : 242.0 * 59.94;
    const int callbacks = static_cast<int>(std::ceil(line_rate * 0.300));
    kp::FusionLineQueue<capacity> queue;

    for (int i = 0; i < callbacks; ++i) {
      auto row = line(pixels, 100.0 + i / line_rate,
                      100.0002 + i / line_rate, i % (pal ? 288 : 242), 1, pal);
      row.field_parity = (i / (pal ? 288 : 242)) % 2;
      if (i < static_cast<int>(capacity)) {
        if (!check(queue.push(row, 10.0 + i / line_rate),
                   pal ? "PAL producer fills queue before worker resumes"
                       : "NTSC producer fills queue before worker resumes")) return false;
      } else if (!check(!queue.push(row, 10.0 + i / line_rate),
                        "paused Fusion consumer causes bounded newest-row rejection")) {
        return false;
      }
    }

    if (!check(queue.size() == capacity && queue.high_watermark() == capacity,
               "queue remains at its fixed capacity during a 300 ms worker pause")) return false;
    if (!check(queue.overflow_count() == static_cast<uint64_t>(callbacks) - capacity,
               "every callback beyond capacity is counted as overflow")) return false;

    // Resume the consumer and drain the stale backlog. A subsequent decoder restart
    // may reset its source-clock epoch; the new generation must be accepted cleanly.
    queue.clear_consumer();
    if (!check(queue.size() == 0, "resumed consumer can release the bounded stale backlog")) return false;
    const uint64_t old_epoch = queue.generation_epoch();
    auto restarted = line(pixels, 0.0, 0.0002, 0, 2, pal);
    restarted.field_parity = 0;
    if (!check(queue.push(restarted, 10.300),
               "new decoder generation recovers after source timestamp reset")) return false;
    if (!check(queue.generation_epoch() == old_epoch + 1,
               "timestamp epoch discontinuity advances the queue generation")) return false;
    if (!check(queue.front() && queue.front()->input_generation == 2 &&
               queue.front()->picture_row == 0,
               "first post-restart row zero is retained for clean field reacquisition")) return false;
  }

  // A backwards timestamp without a generation change is rejected rather than
  // contaminating the monotonic queue; the same reset is legal after a generation change.
  kp::FusionLineQueue<capacity> monotonic;
  auto first = line(pixels, 5.0, 5.0002, 0, 7, false);
  if (!check(monotonic.push(first, 20.0), "enqueue first monotonic timestamp")) return false;
  auto regressed = line(pixels, 4.9, 5.0001, 1, 7, false);
  if (!check(!monotonic.push(regressed, 20.001),
             "same-generation source timestamp regression is rejected")) return false;
  return check(monotonic.source_time_regression_count() == 1,
               "source timestamp regression is independently counted");
}

bool ineligible_matched_pair_uses_held_previous_row() {
  kp::fusion::FusionLineRuntime runtime({0.0001, 0.0, 0.0, 0.0001, true});
  std::array<uint32_t, 720> a{}, b{}, output{};
  a.fill(0xff112233u);
  b.fill(0xff445566u);
  if (!check(runtime.push_a(line(a, 10.0, 10.0002, 0), 10.0002),
             "enqueue eligible row zero for held-row setup")) return false;
  const auto first = runtime.process(10.005, output);
  if (!check(first.output == kp::fusion::FusionRuntimeOutput::SingleA,
             "publish a valid row before the ineligible pair")) return false;

  auto row_a = line(a, 10.025, 10.0252, 1);
  auto row_b = line(b, 10.0251, 10.0253, 1);
  row_a.hsync_locked = false;
  row_b.hsync_locked = false;
  if (!check(runtime.push_a(row_a, 10.0254) && runtime.push_b(row_b, 10.0255),
             "enqueue matching but display-ineligible rows")) return false;
  const auto held = runtime.process(10.030, output);
  return check(held.output == kp::fusion::FusionRuntimeOutput::Held &&
               held.picture_row == 1 && output[0] == a[0] &&
               runtime.diagnostics().held_rows == 1 &&
               runtime.diagnostics().lost_rows == 0 &&
               runtime.diagnostics().ineligible_source_consumes == 0,
               "matched ineligible pair emits the previous row instead of a hole");
}

bool test_diagnostic_counters_are_dormant_but_live_contribution_remains() {
  kp::fusion::FusionLineRuntime runtime({0.001, 0.0, 0.0, 0.0001, true});
  runtime.set_diagnostics_enabled(false);
  std::array<uint32_t, 720> pixels{}, output{};
  pixels.fill(0x00112233u);
  if (!check(runtime.push_b(line(pixels, 0.001, 0.0012, 0), 0.0012), "enqueue B row with diagnostics disabled")) return false;
  runtime.process(0.002, output);
  const auto fallback = runtime.process(0.005, output);
  const auto &diag = runtime.diagnostics();
  return check(fallback.output == kp::fusion::FusionRuntimeOutput::SingleB,
               "single-source fallback still runs with diagnostics disabled") &&
         check(diag.fallback_b_rows == 0 && diag.fallback_wait_expiries == 0,
               "comprehensive runtime counters stay dormant outside capture") &&
         check(diag.window_b_pixels == 720,
               "simple rolling output contribution remains available outside capture");
}

}  // namespace

int main() {
  if (!test_generation_guarded_queue_pop_rejects_restart_race() ||
      !test_wait_then_single_source_fallback() ||
      !test_diagnostic_counters_are_dormant_but_live_contribution_remains() ||
      !test_fallback_keeps_one_source_for_the_remaining_field() ||
      !test_fallback_can_change_lane_only_at_the_exact_next_row() ||
      !test_fallback_accepts_small_gap_for_assembler_reconstruction() ||
      !test_fallback_recovers_after_missing_row_at_next_field_boundary() ||
      !test_pair_registration_rejection_falls_back_to_freshest_source() ||
      !test_successful_pair_reports_registration_confidence() ||
      !test_stale_and_future_rows_never_fallback() ||
      !test_live_clock_acquisition_drains_not_yet_locked_matching_rows() ||
      !test_unlocked_live_clock_uses_b_fallback() ||
      !test_live_clock_acquisition_consumes_matching_rows_in_lockstep() ||
      !test_missing_host_arrival_rejects_unmapped_a_fallback() ||
      !test_a_fallback_uses_host_arrival_not_source_clock() ||
      !test_pal_ntsc_worker_pause_queue_pressure_and_timestamp_recovery() ||
      !test_thirty_minute_mixed_fusion_and_fallback_soak_stays_bounded() ||
      !ineligible_matched_pair_uses_held_previous_row()) return 1;
  std::cout << "Fusion line runtime tests passed\n";
  return 0;
}
