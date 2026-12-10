#include "line_time.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>

namespace {
bool check(bool ok, const char *message) {
  if (!ok) std::cerr << "FAIL: " << message << '\n';
  return ok;
}
bool near(double actual, double expected, double tolerance = 1e-12) {
  return std::abs(actual - expected) <= tolerance;
}

bool test_sample_indexing() {
  constexpr double fs = 2'000'000.0;
  constexpr double t = 123.5;
  auto last = kp::tracked_line_origin_time(101, 0, 0.0, fs, t);
  auto previous = kp::tracked_line_origin_time(101, 1, 0.0, fs, t);
  return check(last && *last == t, "last sample must map exactly to block time") &&
         check(previous && near(*previous, t - 1.0 / fs), "one sample earlier must subtract 1/fs");
}

bool test_fractional_and_earlier_lines() {
  constexpr double fs = 4'000'000.0;
  constexpr double t = 10.0;
  auto fractional = kp::tracked_line_origin_time(1001, 0, 0.25, fs, t);
  auto earlier = kp::tracked_line_origin_time(1001, 99, 0.5, fs, t);
  return check(fractional && near(*fractional, t - 0.25 / fs), "fractional sample coordinate incorrect") &&
         check(earlier && near(*earlier, t - 99.5 / fs), "earlier line coordinate incorrect");
}

bool test_sample_rate_scaling() {
  auto fast = kp::tracked_line_origin_time(21, 10, 0.0, 2'000'000.0, 50.0);
  auto slow = kp::tracked_line_origin_time(21, 10, 0.0, 1'000'000.0, 50.0);
  return check(fast && slow && near(50.0 - *slow, 2.0 * (50.0 - *fast)),
               "time offset must scale inversely with sample rate");
}

bool test_large_sample_counter_and_fraction() {
  constexpr uint64_t end = (uint64_t{1} << 60) + 10;
  constexpr double fs = 2'000'000.0;
  constexpr double t = 1000.0;
  auto result = kp::tracked_line_origin_time(end, 3, 0.5, fs, t);
  return check(result && near(*result, t - 3.5 / fs),
               "fractional offset must remain precise with a counter above 2^53");
}


bool test_absolute_grid_conversion_and_precision_boundary() {
  constexpr double fs = 2'000'000.0;
  constexpr double t = 500.0;
  auto ordinary = kp::tracked_line_origin_time_from_grid(1001, 900.25, fs, t);
  auto before_limit = kp::tracked_line_origin_time_from_grid(
      uint64_t{1} << 52, static_cast<double>((uint64_t{1} << 52) - 2) + 0.5, fs, t);
  auto beyond_limit = kp::tracked_line_origin_time_from_grid(
      (uint64_t{1} << 52) + 1, static_cast<double>(uint64_t{1} << 52), fs, t);
  auto outside_block = kp::tracked_line_origin_time_from_grid(100, 100.0, fs, t);
  auto nan_grid = kp::tracked_line_origin_time_from_grid(
      100, std::numeric_limits<double>::quiet_NaN(), fs, t);
  auto inf_grid = kp::tracked_line_origin_time_from_grid(
      100, std::numeric_limits<double>::infinity(), fs, t);
  return check(ordinary && near(*ordinary, t - 99.75 / fs),
               "absolute grid conversion must preserve integer and fractional distance") &&
         check(before_limit && near(*before_limit, t - 0.5 / fs),
               "last representable fractional grid coordinate must remain valid") &&
         check(!beyond_limit, "grid conversion must reject counters beyond double fractional precision") &&
         check(!outside_block, "grid coordinate at or beyond exclusive block end accepted") &&
         check(!nan_grid && !inf_grid, "non-finite absolute grid coordinate accepted");
}

bool test_invalid_arguments() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  auto invalid = [](uint64_t end, uint64_t whole, double fraction, double fs, double t) {
    return !kp::tracked_line_origin_time(end, whole, fraction, fs, t).has_value();
  };
  return check(invalid(0, 0, 0.0, 1.0, 1.0), "zero exclusive block end accepted") &&
         check(invalid(1, 0, 0.0, 1.0, 0.0), "unknown block time accepted") &&
         check(invalid(2, 2, 0.0, 1.0, 1.0), "sample before block accepted") &&
         check(invalid(2, 1, 0.1, 1.0, 1.0), "fractional coordinate before block accepted") &&
         check(invalid(2, 0, -0.1, 1.0, 1.0), "negative fractional offset accepted") &&
         check(invalid(2, 0, 1.0, 1.0, 1.0), "fractional offset >= 1 accepted") &&
         check(invalid(2, 0, 0.0, 0.0, 1.0), "zero sample rate accepted") &&
         check(invalid(2, 0, 0.0, -1.0, 1.0), "negative sample rate accepted") &&
         check(invalid(2, 0, nan, 1.0, 1.0), "NaN fractional offset accepted") &&
         check(invalid(2, 0, inf, 1.0, 1.0), "infinite fractional offset accepted") &&
         check(invalid(2, 0, 0.0, inf, 1.0), "infinite sample rate accepted") &&
         check(invalid(6, 5, 0.0, std::numeric_limits<double>::min(), 1.0),
               "overflowing sample-time offset accepted") &&
         check(invalid(2, 0, 0.0, 1.0, nan), "NaN block time accepted") &&
         check(invalid(2, 0, 0.0, 1.0, inf), "infinite block time accepted");
}
}  // namespace

int main() {
  if (!test_sample_indexing() || !test_fractional_and_earlier_lines() ||
      !test_sample_rate_scaling() || !test_large_sample_counter_and_fraction() ||
      !test_absolute_grid_conversion_and_precision_boundary() || !test_invalid_arguments())
    return 1;
  std::cout << "Tracked line-origin time tests passed\n";
  return 0;
}
