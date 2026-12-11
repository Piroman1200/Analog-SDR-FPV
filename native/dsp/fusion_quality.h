// Deterministic decoded-line quality estimation for post-decoder RGBX fusion.
#pragma once

#include "video.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace kp::fusion {

struct QualityOptions {
  int region_pixels = 4;             // Supported starting points: 2, 4, 8, 16.
  double now_seconds = 0;            // Caller steady-clock time; required for stale-line rejection.
  double max_line_age_seconds = 0.05; // Initial bound, tune with replay measurements.
  bool require_colour = true;
};

struct QualityLine {
  std::vector<float> score;
  std::vector<uint8_t> eligible;
};

struct QualityPair {
  QualityLine a;
  QualityLine b;
  bool compatible = false;
};

// Scores are normalized [0,1] and comparable between the two already registered lines.
// Compatibility is checked before either line can be selected. No pixels are blended.
QualityPair estimate_quality_pair(const CompletedLine &a, std::span<const uint32_t> pixels_a,
                                  const CompletedLine &b, std::span<const uint32_t> pixels_b,
                                  const QualityOptions &options = {});

} // namespace kp::fusion
