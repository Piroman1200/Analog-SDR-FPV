#include "fusion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <span>
#include <vector>

using kp::fusion::RegionSelector;
using kp::fusion::SourceLine;

namespace {
bool check(bool condition, const char *message) {
  if (!condition) std::cerr << "FAIL: " << message << '\n';
  return condition;
}

bool test_region_widths() {
  constexpr int width = 37; // deliberately not divisible by any tested region width
  const std::vector<uint32_t> a(width, 0x11223344u), b(width, 0x55667788u);
  std::vector<uint32_t> output(width, 0u);
  for (int region_pixels : {2, 4, 8, 16}) {
    const std::size_t count = static_cast<std::size_t>((width + region_pixels - 1) / region_pixels);
    std::vector<float> qa(count), qb(count);
    std::vector<uint8_t> eligible(count, 1);
    for (std::size_t r = 0; r < count; ++r) {
      qa[r] = (r % 2 == 0) ? 0.9f : 0.1f;
      qb[r] = (r % 2 == 0) ? 0.1f : 0.9f;
    }
    SourceLine sa{a, qa, eligible}, sb{b, qb, eligible};
    RegionSelector selector({region_pixels, 0.05f, 1});
    if (!check(selector.fuse(sa, sb, output), "valid region-width input rejected")) return false;
    for (int x = 0; x < width; ++x) {
      const std::size_t region = static_cast<std::size_t>(x / region_pixels);
      const uint32_t expected = region % 2 == 0 ? a[x] : b[x];
      if (!check(output[x] == expected, "wrong source selected or final partial region mishandled")) return false;
    }
  }
  return true;
}

bool test_eligibility_and_invalid_quality() {
  constexpr int width = 12;
  std::array<uint32_t, width> a{}, b{}, output{};
  a.fill(1u); b.fill(2u);
  std::array<float, 3> qa{0.9f, 0.9f, std::numeric_limits<float>::quiet_NaN()};
  std::array<float, 3> qb{0.1f, 0.8f, 0.8f};
  std::array<uint8_t, 3> ea{1, 0, 1}, eb{1, 1, 1};
  RegionSelector selector({4, 0.05f, 1});
  if (!check(selector.fuse({a, qa, ea}, {b, qb, eb}, output),
             "eligibility test input rejected")) return false;
  for (int x = 0; x < 4; ++x) if (!check(output[x] == 1u, "valid A source not selected")) return false;
  for (int x = 4; x < 8; ++x) if (!check(output[x] == 2u, "hard eligibility did not force B")) return false;
  for (int x = 8; x < 12; ++x) if (!check(output[x] == 2u, "non-finite quality was treated as eligible")) return false;

  qa[2] = 1.1f; // scores are contractually normalized to [0, 1]
  if (!check(selector.fuse({a, qa, ea}, {b, qb, eb}, output),
             "out-of-range quality input rejected instead of gated")) return false;
  for (int x = 8; x < 12; ++x)
    if (!check(output[x] == 2u, "out-of-range quality score was treated as eligible")) return false;

  ea[1] = 0; eb[1] = 0;
  if (!check(selector.fuse({a, qa, ea}, {b, qb, eb}, output),
             "no-source fallback input rejected")) return false;
  for (int x = 4; x < 8; ++x)
    if (!check(output[x] == 0xff000000u, "no-source region did not become opaque black")) return false;
  return true;
}

bool test_hysteresis_and_reset() {
  constexpr int width = 8;
  std::array<uint32_t, width> a{}, b{}, output{};
  a.fill(1u); b.fill(2u);
  std::array<float, 2> qa{0.9f, 0.9f}, qb{0.6f, 0.6f};
  std::array<uint8_t, 2> eligible{1, 1};
  RegionSelector selector({4, 0.05f, 2, 1.0f});
  SourceLine sa{a, qa, eligible}, sb{b, qb, eligible};
  if (!check(selector.fuse(sa, sb, output), "initial hysteresis line rejected")) return false;
  for (uint32_t p : output) if (!check(p == 1u, "initial best source A not selected")) return false;

  qa = {0.6f, 0.6f}; qb = {0.9f, 0.9f};
  if (!check(selector.fuse(sa, sb, output), "first challenger line rejected")) return false;
  for (uint32_t p : output) if (!check(p == 1u, "selector switched before dwell elapsed")) return false;
  if (!check(selector.fuse(sa, sb, output), "second challenger line rejected")) return false;
  for (uint32_t p : output) if (!check(p == 2u, "selector did not switch after dwell")) return false;

  selector.reset();
  if (!check(selector.fuse(sa, sb, output), "selector failed after reset")) return false;
  for (uint32_t p : output) if (!check(p == 2u, "reset did not clear selection state")) return false;
  return true;
}

bool test_aliased_source_and_output() {
  // Two regions are essential: the first shifted destination write overlaps the
  // final source pixel consumed by the second region.
  constexpr std::size_t width = 16;
  std::array<uint32_t, width> b{};
  b.fill(0xeeeeeeeeu);
  std::array<float, 2> qa{0.9f, 0.9f}, qb{0.1f, 0.1f};
  std::array<uint8_t, 2> eligible{1, 1};
  RegionSelector selector({8, 0.05f, 1});

  // Exact in-place output must preserve every selected source pixel in both regions.
  std::array<uint32_t, width> exact{};
  for (std::size_t i = 0; i < width; ++i) exact[i] = static_cast<uint32_t>(100 + i);
  const auto exact_before = exact;
  if (!check(selector.fuse({exact, qa, eligible}, {b, qb, eligible}, exact),
             "exact source/output alias rejected")) return false;
  if (!check(exact == exact_before, "exact source/output alias corrupted pixels")) return false;

  // Destination begins one pixel into the source. Region 0 writes over source[8],
  // which region 1 still needs; only a full-span snapshot makes this safe.
  std::array<uint32_t, width + 1> shifted{};
  for (std::size_t i = 0; i < width + 1; ++i) shifted[i] = static_cast<uint32_t>(200 + i);
  std::array<uint32_t, width> expected{};
  std::copy_n(shifted.begin(), width, expected.begin());
  std::span<const uint32_t> source(shifted.data(), width);
  std::span<uint32_t> destination(shifted.data() + 1, width);
  selector.reset();
  if (!check(selector.fuse({source, qa, eligible}, {b, qb, eligible}, destination),
             "partially overlapping source/output rejected")) return false;
  for (std::size_t i = 0; i < width; ++i)
    if (!check(destination[i] == expected[i], "partial source/output overlap corrupted a region")) return false;

  // Repeat with source B selected and aliased to the output. Both source positions
  // must be snapshotted symmetrically; this is not specific to input A.
  std::array<uint32_t, width + 1> shifted_b{};
  for (std::size_t i = 0; i < width + 1; ++i) shifted_b[i] = static_cast<uint32_t>(300 + i);
  std::copy_n(shifted_b.begin(), width, expected.begin());
  std::span<const uint32_t> source_b(shifted_b.data(), width);
  std::span<uint32_t> destination_b(shifted_b.data() + 1, width);
  qa = {0.1f, 0.1f};
  qb = {0.9f, 0.9f};
  selector.reset();
  if (!check(selector.fuse({b, qa, eligible}, {source_b, qb, eligible}, destination_b),
             "partially overlapping source B/output rejected")) return false;
  for (std::size_t i = 0; i < width; ++i)
    if (!check(destination_b[i] == expected[i], "partial source B/output overlap corrupted a region")) return false;
  return true;
}

bool test_bad_input_does_not_write_output() {
  constexpr int width = 8;
  std::array<uint32_t, width> a{}, b{}, output{};
  output.fill(77u);
  std::array<float, 2> quality{0.5f, 0.5f};
  std::array<uint8_t, 2> eligible{1, 1};
  RegionSelector selector({4, 0.05f, 1});
  SourceLine malformed{a, std::span<const float>(quality.data(), 1), eligible};
  SourceLine valid{b, quality, eligible};
  if (!check(!selector.fuse(malformed, valid, output), "malformed region count accepted")) return false;
  for (uint32_t p : output) if (!check(p == 77u, "output modified after malformed input")) return false;

  SourceLine short_pixels{std::span<const uint32_t>(a.data(), 3), quality, eligible};
  if (!check(!selector.fuse(short_pixels, valid, output), "short source pixel span accepted")) return false;
  for (uint32_t p : output) if (!check(p == 77u, "output modified after short source span")) return false;
  return true;
}

bool test_temporal_smoothing_and_immediate_failover() {
  constexpr std::size_t width = 8;
  std::array<uint32_t, width> a{}, b{}, output{};
  a.fill(1u); b.fill(2u);
  std::array<float, 1> qa{0.60f}, qb{0.55f};
  std::array<uint8_t, 1> ea{1}, eb{1};
  RegionSelector selector({8, 0.03f, 2, 0.25f});
  SourceLine sa{a, qa, ea}, sb{b, qb, eb};

  if (!check(selector.fuse(sa, sb, output), "smoothed selector rejected initial row")) return false;
  for (uint32_t p : output)
    if (!check(p == 1u, "initial quality winner was not selected")) return false;

  // Small alternating score changes model noisy per-row quality estimates.
  for (int line = 0; line < 16; ++line) {
    qa[0] = (line & 1) ? 0.54f : 0.58f;
    qb[0] = (line & 1) ? 0.57f : 0.53f;
    if (!check(selector.fuse(sa, sb, output), "selector rejected score-jitter row")) return false;
    for (uint32_t p : output)
      if (!check(p == 1u, "small score jitter caused region source flicker")) return false;
  }

  qa[0] = 0.40f; qb[0] = 0.95f;
  bool switched = false;
  for (int line = 0; line < 12; ++line) {
    if (!check(selector.fuse(sa, sb, output), "selector rejected sustained challenger row")) return false;
    switched = output[0] == 2u;
    if (switched) break;
  }
  if (!check(switched, "selector did not follow a sustained quality improvement")) return false;

  // Eligibility loss bypasses EMA and dwell: stale data must never be held by smoothing.
  eb[0] = 0;
  if (!check(selector.fuse(sa, sb, output), "selector rejected hard-loss fallback row")) return false;
  for (uint32_t p : output)
    if (!check(p == 1u, "invalid selected source was not replaced immediately")) return false;
  return true;
}

} // namespace

int main() {
  if (!test_region_widths() || !test_eligibility_and_invalid_quality() ||
      !test_hysteresis_and_reset() || !test_temporal_smoothing_and_immediate_failover() ||\n      !test_aliased_source_and_output() ||
      !test_bad_input_does_not_write_output()) return 1;
  std::cout << "Fusion region selector tests passed\n";
  return 0;
}
