#include "line_time.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>

namespace {
bool check(bool ok, const char *message) {
  if (!ok) std::cerr << "FAIL: " << message << '\\n';
  return ok;
}
bool near(double actual, double expected, double tolerance = 1e-12) {
  return std::abs(actual - expected) <= tolerance;
}

bool test_sample_indexing() {
  constexpr double fs = 2'000'000.0;
  constexpr double t = 123.5;
  auto last = kp::tracked_line_origin_time(101, 100.0, fs, t);
  auto previous = kp::tracked_line_origin_time(101, 99.0, fs, t);
  return check(last && *last == t, "last sample must map exactly to block time") &&
         check(previous && near(*previous, t - 1.0 / fs), "one sample earlier must subtract 1/fs");
}

bool test_fractional_and_earlier_lines() {
  constexpr double fs = 4'000'000.0;
  constexpr double t = 10.0;
  auto fractional = kp::tracked_line_origin_time(1001, 999.75, fs, t);
  auto earlier = kp::tracked_line_origin_time(1001, 900.5, fs, t);
  return check(fractional && near(*fractional, t - 0.25 / fs), "fractional sample coordinate incorrect") &&
         check(earlier && near(*earlier, t - 99.5 / fs), "earlier line coordinate incorrect");
}

bool test_sample_rate_scaling() {
  auto fast = kp::tracked_line_origin_time(21, 10.0, 2'000'000.0, 50.0);
  auto slow = kp::tracked_line_origin_time(21, 10.0, 1'000'000.0, 50.0);
  return check(fast && slow && near(50.0 - *fast, 2.0 * (50.0 - *slow)),
               "time offset must scale inversely with sample rate");
}

bool test_large_sample_counter() {
  constexpr uint64_t end = (uint64_t{1} << 32) + 10;
  constexpr double fs = 2'000'000.0;
  constexpr double t = 1000.0;
  auto result = kp::tracked_line_origin_time(end, static_cast<double>(end - 1) - 3.5, fs, t);
  return check(result && near(*result, t - 3.5 / fs), "sample counter above 2^32 was narrowed or misindexed");
}

bool test_invalid_arguments() {
  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  auto invalid = [](uint64_t end, double line, double fs, double t) {
    return !kp::tracked_line_origin_time(end, line, fs, t).has_value();
  };
  return check(invalid(0, 0.0, 1.0, 1.0), "zero exclusive block end accepted") &&
         check(invalid(1, 0.0, 1.0, 0.0), "unknown block time accepted") &&
         check(invalid(2, -0.1, 1.0, 1.0), "negative line coordinate accepted") &&
         check(invalid(2, 1.1, 1.0, 1.0), "future line coordinate accepted") &&
         check(invalid(2, 0.0, 0.0, 1.0), "zero sample rate accepted") &&
         check(invalid(2, 0.0, -1.0, 1.0), "negative sample rate accepted") &&
         check(invalid(2, nan, 1.0, 1.0), "NaN line coordinate accepted") &&
         check(invalid(2, 0.0, inf, 1.0), "infinite sample rate accepted") &&
         check(invalid(2, 0.0, 1.0, nan), "NaN block time accepted") &&
         check(invalid(2, 0.0, 1.0, inf), "infinite block time accepted");
}
}  // namespace

int main() {
  if (!test_sample_indexing() || !test_fractional_and_earlier_lines() ||
      !test_sample_rate_scaling() || !test_large_sample_counter() || !test_invalid_arguments())
    return 1;
  std::cout << "Tracked line-origin time tests passed\\n";
  return 0;
}
