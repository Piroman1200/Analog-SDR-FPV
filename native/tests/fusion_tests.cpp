#include "fusion.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <iostream>

using kp::fusion::RegionSelector;
using kp::fusion::SelectorOptions;
using kp::fusion::SourceLine;

int main() {
  constexpr int width = 10;
  constexpr size_t regions = 3;
  const std::array<uint32_t, width> a{1,1,1,1,1,1,1,1,1,1};
  const std::array<uint32_t, width> b{2,2,2,2,2,2,2,2,2,2};
  std::array<uint32_t, width> out{};

  std::array<float, regions> qa{0.8f, 0.2f, 0.7f}, qb{0.4f, 0.9f, 0.6f};
  std::array<uint8_t, regions> ea{1,1,1}, eb{1,1,1};
  SourceLine sa{a.data(), qa, ea}, sb{b.data(), qb, eb};
  RegionSelector selector({4, 0.05f, 1});
  assert(selector.fuse(sa, sb, out.data(), width));
  for (int x = 0; x < 4; ++x) assert(out[x] == 1);
  for (int x = 4; x < 8; ++x) assert(out[x] == 2);
  for (int x = 8; x < 10; ++x) assert(out[x] == 1);

  // A hard eligibility failure overrides quality and switches immediately.
  ea[0] = 0;
  assert(selector.fuse(sa, sb, out.data(), width));
  for (int x = 0; x < 4; ++x) assert(out[x] == 2);

  // No eligible source produces opaque black, not stale pixels.
  ea[1] = 0;
  eb[1] = 0;
  assert(selector.fuse(sa, sb, out.data(), width));
  for (int x = 4; x < 8; ++x) assert(out[x] == 0xff000000u);

  // Hysteresis: a better challenger must remain better for the configured dwell.
  ea = {1,1,1}; eb = {1,1,1};
  qa = {0.9f,0.9f,0.9f}; qb = {0.6f,0.6f,0.6f};
  RegionSelector delayed({4, 0.05f, 2});
  assert(delayed.fuse(sa, sb, out.data(), width));
  for (int x = 0; x < 4; ++x) assert(out[x] == 1); // establish source A
  qa = {0.6f,0.6f,0.6f}; qb = {0.9f,0.9f,0.9f};
  assert(delayed.fuse(sa, sb, out.data(), width));
  for (int x = 0; x < 4; ++x) assert(out[x] == 1); // first line: challenger pending
  assert(delayed.fuse(sa, sb, out.data(), width));
  for (int x = 0; x < 4; ++x) assert(out[x] == 2); // second line: switch

  // Input shape errors must not write the output.
  out.fill(77);
  SourceLine malformed{a.data(), std::span<const float>(qa.data(), 1), ea};
  assert(!delayed.fuse(malformed, sb, out.data(), width));
  for (uint32_t pixel : out) assert(pixel == 77);

  std::cout << "Fusion region selector tests passed\n";
}
