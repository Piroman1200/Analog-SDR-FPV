#include "optical_sequence.h"
#include <cmath>
#include <initializer_list>
#include <iostream>

namespace {
bool check(bool ok, const char *what) {
  if (!ok) std::cerr << "FAIL: " << what << std::endl;
  return ok;
}

bool sequence_is_deterministic_and_bounded() {
  kp::OpticalTransitionSequence defaults;
  if (!check(defaults.valid(), "default sequence is valid and rate-limited")) return false;
  kp::OpticalTransitionSequence a({0x12345678u, 125, 197, 8});
  kp::OpticalTransitionSequence b({0x12345678u, 125, 197, 8});
  if (!check(a.valid() && b.valid(), "valid sequence configuration")) return false;
  bool saw_black = false, saw_white = false, varied = false, saw_change = false, saw_hold = false;
  bool previous = false;
  uint16_t first = 0;
  for (int i = 0; i < 128; ++i) {
    const auto x = a.next(), y = b.next();
    if (!check(x.index == static_cast<uint32_t>(i) && x.index == y.index &&
               x.white == y.white && x.changed == y.changed && x.hold_ms == y.hold_ms,
               "same seed produces same sequence")) return false;
    if (!check(x.hold_ms >= 125 && x.hold_ms <= 197, "hold interval is within conservative rate bounds"))
      return false;
    if (i == 0) first = x.hold_ms;
    else varied |= x.hold_ms != first;
    saw_white |= x.white;
    saw_black |= !x.white;
    saw_change |= x.changed;
    saw_hold |= !x.changed;
    if (x.changed != (x.white != previous)) return check(false, "changed flag matches PRBS state");
    previous = x.white;
  }
  return check(saw_black && saw_white, "sequence contains both target states") &&
         check(saw_change && saw_hold, "PRBS includes transitions and repeated-state intervals") &&
         check(varied, "transition timing is not a fixed-period blink");
}

bool invalid_rate_is_rejected() {
  kp::OpticalTransitionSequence too_fast({1u, 10, 30, 8});
  kp::OpticalTransitionSequence zero_seed({0u, 125, 197, 8});
  return check(!too_fast.valid() && !zero_seed.valid(), "unsafe/degenerate configurations rejected");
}

bool robust_statistics_are_bounded() {
  kp::OpticalLatencySamples<8> s;
  if (!check(!s.summary().valid, "empty sample set has no result")) return false;
  for (double v : {10.0, 11.0, 12.0, 13.0, 1000.0})
    if (!check(s.add(v), "valid sample accepted")) return false;
  if (!check(!s.add(-1.0) && !s.add(NAN) && !s.add(10001.0), "invalid samples rejected")) return false;
  const auto r = s.summary();
  if (!check(r.valid && r.count == 5 && std::abs(r.median_ms - 12.0) < 1e-9, "median resists an outlier"))
    return false;
  if (!check(std::abs(r.mad_ms - 1.0) < 1e-9 && std::abs(r.spread95_ms - 2.96) < 1e-9,
             "MAD spread is reported independently")) return false;
  if (!check(s.add(14.0) && s.add(15.0) && s.add(16.0), "capacity can be filled")) return false;
  return check(!s.add(17.0), "sample storage remains bounded");
}
}  // namespace

int main() {
  if (!sequence_is_deterministic_and_bounded() || !invalid_rate_is_rejected() ||
      !robust_statistics_are_bounded()) return 1;
  std::cout << "Optical sequence/statistics tests passed" << std::endl;
  return 0;
}
