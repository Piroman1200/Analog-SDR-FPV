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

bool decoded_line_noise_metric() {
  std::array<uint32_t, 128> clean{}, snow{}, red_edges{}, blue_edges{};
  for (std::size_t i = 0; i < clean.size(); ++i) {
    const uint32_t y = static_cast<uint32_t>(40 + i / 2);
    clean[i] = 0xff000000u | (y << 16) | (y << 8) | y;
    const uint32_t n = ((i * 73 + 19) % 2) ? 230u : 25u;
    snow[i] = 0xff000000u | (n << 16) | (n << 8) | n;
    const uint32_t edge = (i % 2) ? 255u : 0u;
    // Decoder RGBX bytes are stored in a uint32_t as 0xXXBBGGRR.
    red_edges[i] = 0xff000000u | edge;
    blue_edges[i] = 0xff000000u | (edge << 16);
  }
  const float clean_noise = kp::decoded_line_static_noise(clean);
  const float snow_noise = kp::decoded_line_static_noise(snow);
  const float red_noise = kp::decoded_line_static_noise(red_edges);
  const float blue_noise = kp::decoded_line_static_noise(blue_edges);
  return check(clean_noise < snow_noise, "decoded static estimator did not distinguish clean line from snow") &&
         check(clean_noise >= 0.0f && snow_noise <= 1.0f, "decoded static estimate outside [0,1]") &&
         check(red_noise > blue_noise, "decoded static estimator interpreted RGBX red and blue bytes in reverse") &&
         check(kp::decoded_line_static_noise({}) == 1.0f, "empty line was not rejected conservatively");
}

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

bool session_selects_best_and_returns_to_it() {
  kp::RetuneSession session;
  if (!check(session.start(200.0, {100.0, 200.0, 300.0}), "valid session did not start")) return false;
  if (!check(session.current_frequency() == 100.0, "session did not start at first plan frequency")) return false;
  if (!check(!session.submit({200.0, true, 10, 0.1f, 1.0f, 20.0f, true, 0.0f}),
             "session accepted a measurement for the wrong frequency")) return false;
  if (!check(session.submit({100.0, true, 10, 0.35f, 0.9f, 15.0f, true, 0.1f}),
             "session rejected current candidate")) return false;
  if (!check(!session.submit({100.0, true, 10, 0.1f, 1.0f, 20.0f, true, 0.0f}),
             "session accepted duplicate measurement")) return false;
  auto action = session.advance();
  if (!check(action.tune && action.frequency_hz == 200.0 && !action.finished,
             "session did not advance to second frequency")) return false;
  if (!check(session.submit({200.0, true, 10, 0.08f, 0.95f, 18.0f, true, 0.05f}),
             "session rejected second candidate")) return false;
  action = session.advance();
  if (!check(action.tune && action.frequency_hz == 300.0 && !action.finished,
             "session did not advance to third frequency")) return false;
  if (!check(session.submit({300.0, false, 0, 0.0f, 1.0f, 30.0f, true, 0.0f}),
             "session rejected no-video candidate record")) return false;
  action = session.advance();
  if (!check(action.tune && !action.finished && action.selected_candidate &&
             action.frequency_hz == 200.0 && session.state() == kp::RetuneSessionState::TuneBest,
             "session did not request the best usable candidate")) return false;
  if (!check(session.confirm_final_tune(), "final tune acknowledgement rejected")) return false;
  return check(session.state() == kp::RetuneSessionState::Finished,
               "session did not finish after final tune acknowledgement");
}

bool session_restores_original_without_usable_video() {
  kp::RetuneSession session;
  if (!check(session.start(200.0, {100.0, 200.0, 300.0}), "no-video session did not start")) return false;
  if (!check(session.submit({100.0, false, 0, 0.0f, 0.0f, 0.0f, false, 0.0f}),
             "no-video candidate was not recorded")) return false;
  session.advance();
  if (!check(session.submit({200.0, true, 0, 0.1f, 1.0f, 20.0f, true, 0.0f}),
             "zero-frame candidate was not recorded")) return false;
  session.advance();
  if (!check(session.submit({300.0, false, 0, 0.0f, 0.0f, 0.0f, false, 0.0f}),
             "final no-video candidate was not recorded")) return false;
  const auto action = session.advance();
  if (!check(action.tune && !action.finished && !action.selected_candidate &&
             action.frequency_hz == 200.0 &&
             session.state() == kp::RetuneSessionState::RestoreOriginal,
             "session did not request original-frequency restoration")) return false;
  if (!check(session.confirm_restored(), "restoration confirmation rejected")) return false;
  return check(session.state() == kp::RetuneSessionState::Finished,
               "session did not finish after restoration");
}

bool session_cancel_restores_original() {
  kp::RetuneSession session;
  if (!check(session.start(200.0, {100.0, 200.0, 300.0}), "cancel session did not start")) return false;
  const auto action = session.cancel();
  if (!check(action.tune && action.frequency_hz == 200.0 && action.cancelled &&
             !action.finished && session.cancelled(),
             "cancellation did not request original-frequency restoration")) return false;
  if (!check(!session.cancel().tune, "repeated cancellation issued another tune")) return false;
  return check(session.confirm_restored() && session.state() == kp::RetuneSessionState::Finished,
               "cancelled session did not finish after restoration");
}

bool session_rejects_malformed_plans() {
  kp::RetuneSession session;
  return check(!session.start(200.0, {}), "empty session plan accepted") &&
         check(!session.start(200.0, {100.0, 300.0}), "plan without selected centre accepted") &&
         check(!session.start(200.0, {100.0, 200.0, 200.0}), "duplicate plan frequency accepted") &&
         check(!session.start(200.0, {200.0, 100.0, 300.0}), "unordered plan accepted") &&
         check(!session.start(std::numeric_limits<double>::quiet_NaN(), {100.0, 200.0}),
               "non-finite original frequency accepted");
}


bool session_can_cancel_pending_final_tune() {
  kp::RetuneSession session;
  if (!check(session.start(200.0, {200.0}), "single-frequency session did not start")) return false;
  if (!check(session.submit({200.0, true, 5, 0.1f, 1.0f, 20.0f, true, 0.0f}),
             "single-frequency candidate was rejected")) return false;
  const auto selected = session.advance();
  if (!check(selected.tune && selected.selected_candidate &&
             session.state() == kp::RetuneSessionState::TuneBest,
             "session did not wait for final tune")) return false;
  const auto cancelled = session.cancel();
  if (!check(cancelled.tune && cancelled.cancelled && cancelled.frequency_hz == 200.0 &&
             session.state() == kp::RetuneSessionState::RestoreOriginal,
             "cancelling pending final tune did not request restoration")) return false;
  return check(session.confirm_restored() && session.state() == kp::RetuneSessionState::Finished,
               "pending-final-tune cancellation did not finish after restore");
}

}  // namespace

int main() {
  if (!decoded_line_noise_metric() || !bounded_grid_plan() || !clip_to_hardware_limits() || !invalid_plans_are_empty() ||
      !video_quality_beats_rssi_absence() || !reject_invalid_metrics_and_no_signal() ||
      !session_selects_best_and_returns_to_it() || !session_restores_original_without_usable_video() ||
      !session_cancel_restores_original() || !session_rejects_malformed_plans() ||
      !session_can_cancel_pending_final_tune()) return 1;
  std::cout << "Local retune planning tests passed\n";
  return 0;
}
