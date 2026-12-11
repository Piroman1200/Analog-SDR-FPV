#include "retune.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

namespace {
bool check(bool ok, const char *message) {
  if (!ok) std::cerr << "FAIL: " << message << '\n';
  return ok;
}
using kp::RetuneCandidate;

bool bounded_grid_plan() {
  const auto p = kp::local_retune_plan(5'800'000'000.0, 1'000'000.0, 250'000.0,
                                       5'300'000'000.0, 6'000'000'000.0);
  if (!check(p.size() == 9, "±1 MHz / 250 kHz plan must contain nine points")) return false;
  if (!check(p.front() == 5'799'000'000.0 && p[4] == 5'800'000'000.0 &&
             p.back() == 5'801'000'000.0, "plan is not centred or ordered")) return false;
  for (std::size_t i = 1; i < p.size(); ++i)
    if (!check(p[i] - p[i - 1] == 250'000.0, "plan step changed")) return false;
  return true;
}

bool clip_to_hardware_limits() {
  const auto p = kp::local_retune_plan(5'300'500'000.0, 1'000'000.0, 250'000.0,
                                       5'300'000'000.0, 6'000'000'000.0);
  if (!check(!p.empty() && p.front() >= 5'300'000'000.0 && p.back() <= 5'301'500'000.0,
             "plan exceeded receiver limits or requested local range")) return false;
  if (!check(std::find(p.begin(), p.end(), 5'300'500'000.0) != p.end(),
             "selected centre missing from clipped plan")) return false;
  return true;
}

bool invalid_plans_are_empty() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  return check(kp::local_retune_plan(nan, 1, 1, 0, 10).empty(), "NaN centre accepted") &&
         check(kp::local_retune_plan(5, -1, 1, 0, 10).empty(), "negative range accepted") &&
         check(kp::local_retune_plan(5, 1, 0, 0, 10).empty(), "zero step accepted") &&
         check(kp::local_retune_plan(11, 1, 1, 0, 10).empty(), "centre outside hardware limits accepted") &&
         check(kp::local_retune_plan(5, 1, 1, 10, 0).empty(), "reversed limits accepted");
}

bool video_quality_beats_rssi_absence() {
  const std::array<RetuneCandidate, 4> candidates{{
      {5.800e9, false, 0, 0.0f, 1.0f, 30.0f, true, 0.0f}, // strong carrier, no video
      {5.801e9, true, 12, 0.45f, 0.95f, 18.0f, true, 0.1f},
      {5.802e9, true, 12, 0.12f, 0.90f, 15.0f, true, 0.1f},
      {5.803e9, true, 12, 0.08f, 0.35f, 3.0f, false, 0.0f}, // cleaner but unstable lock
  }};
  const auto best = kp::best_retune_candidate(candidates);
  return check(best && best->candidate_index == 2,
               "best decoded-video candidate not selected (or carrier without video won)");
}

bool reject_invalid_metrics_and_no_signal() {
  const std::array<RetuneCandidate, 3> invalid{{
      {5.8e9, true, 1, std::numeric_limits<float>::quiet_NaN(), 1, 20, true, 0},
      {5.8e9, true, 0, 0.1f, 1, 20, true, 0},
      {5.8e9, false, 10, 0.1f, 1, 20, true, 0},
  }};
  return check(!kp::best_retune_candidate(invalid), "invalid/no-video candidates produced a winner");
}
}  // namespace

int main() {
  if (!bounded_grid_plan() || !clip_to_hardware_limits() || !invalid_plans_are_empty() ||
      !video_quality_beats_rssi_absence() || !reject_invalid_metrics_and_no_signal() ||\n      !session_selects_best_and_returns_to_it() || !session_restores_original_without_usable_video() ||\n      !session_cancel_restores_original() || !session_rejects_malformed_plans()) return 1;
  std::cout << "Local retune planning tests passed\n";
  return 0;
}
