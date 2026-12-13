#include "fusion_frame_assembler.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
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

bool field_strips_are_line_doubled_and_complete() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare();
  std::array<uint32_t, 4> pixels{0xff010101u, 0xff020202u, 0xff030303u, 0xff040404u};
  std::vector<int> y0, y1;
  std::vector<std::vector<uint32_t>> snapshots;
  kp::FrameSink sink = [&](const kp::Frame &f) {
    y0.push_back(f.y0);
    y1.push_back(f.y1);
    const auto *p = reinterpret_cast<const uint32_t *>(f.data);
    snapshots.emplace_back(p, p + static_cast<size_t>(f.width) * f.height);
  };
  if (!check(assembler.push(row(0), pixels.data(), sink), "accept first row")) return false;
  pixels.fill(0xff050505u);
  if (!check(assembler.push(row(1), pixels.data(), sink), "accept second row")) return false;
  if (!check(y0 == std::vector<int>{0, 2} && y1 == std::vector<int>{2, 4},
             "emit contiguous two-line strips")) return false;
  if (!check(snapshots.size() == 2 && snapshots[0][0] == 0xff010101u &&
             snapshots[0][4] == 0xff010101u && snapshots[1][8] == 0xff050505u &&
             snapshots[1][12] == 0xff050505u,
             "duplicate each field row into adjacent display rows")) return false;
  return check(assembler.next_row() == 2, "advance field row cursor");
}

bool reject_gaps_duplicates_and_mid_field_identity_changes() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare();
  std::array<uint32_t, 4> pixels{};
  kp::FrameSink sink = [](const kp::Frame &) {};
  if (!check(!assembler.push(row(1), pixels.data(), sink), "do not start from a partial field")) return false;
  if (!check(assembler.push(row(0), pixels.data(), sink), "start at row zero")) return false;
  if (!check(!assembler.push(row(2), pixels.data(), sink), "reject a missing row")) return false;
  if (!check(!assembler.push(row(3), pixels.data(), sink), "do not resume a torn field")) return false;
  if (!check(assembler.push(row(0, false, 8), pixels.data(), sink), "restart cleanly at next field")) return false;
  auto changed = row(1, false, 8);
  changed.decoder_generation++;
  if (!check(!assembler.push(changed, pixels.data(), sink),
             "reject source generation change mid-field")) return false;
  return check(!assembler.push(row(1, false, 8), pixels.data(), sink),
               "do not resume the old field after a mid-field generation change");
}

bool pal_uses_full_pal_field_height() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare();
  std::array<uint32_t, 4> pixels{};
  int height = 0;
  kp::FrameSink sink = [&](const kp::Frame &f) { height = f.height; };
  return check(assembler.push(row(0, true), pixels.data(), sink) && height == 576,
               "PAL field strips use 576-line frame dimensions");
}

bool full_frame_mode_waits_for_complete_field() {
  kp::fusion::FusionFieldAssembler assembler;
  assembler.prepare();
  std::array<uint32_t, 4> pixels{0xff010203u, 0xff040506u, 0xff070809u, 0xff0a0b0cu};
  int calls = 0, y0 = -1, y1 = -1;
  kp::LineTimes times{};
  kp::FrameSink sink = [&](const kp::Frame &f) {
    ++calls;
    y0 = f.y0;
    y1 = f.y1;
    times = f.times;
  };
  for (int i = 0; i < 241; ++i) {
    if (!check(assembler.push(row(i), pixels.data(), sink, false), "accept row in full-frame mode")) return false;
    if (!check(calls == 0, "do not publish partial field in full-frame mode")) return false;
  }
  if (!check(assembler.push(row(241), pixels.data(), sink, false), "complete full field")) return false;
  return check(calls == 1 && y0 == 0 && y1 == 484 &&
               std::abs(times.t_first - 1.0) < 1e-12 &&
               std::abs(times.t_last - (1.0 + 241 * 0.000064)) < 1e-9,
               "publish one complete frame with first/last row timestamps");
}
}  // namespace

int main() {
  if (!field_strips_are_line_doubled_and_complete() ||
      !reject_gaps_duplicates_and_mid_field_identity_changes() ||
      !pal_uses_full_pal_field_height() ||
      !full_frame_mode_waits_for_complete_field()) return 1;
  std::cout << "Fusion frame assembler tests passed\n";
  return 0;
}
