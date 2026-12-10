// SDR FPV: post-decoder hard pixel-region selector prototype.
// Selects complete RGBX pixels from one already-registered source per region.
// This module does not perform synchronization, quality estimation, or pixel blending.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace kp::fusion {

struct SourceLine {
  const uint32_t *pixels = nullptr;
  // One quality and eligibility value per output region.
  std::span<const float> quality;
  std::span<const uint8_t> eligible;
};

struct SelectorOptions {
  int region_pixels = 4;
  float switch_margin = 0.05f;
  unsigned switch_dwell_lines = 2;
};

class RegionSelector {
public:
  explicit RegionSelector(SelectorOptions options = {});

  // Fuse one pair of corresponding, already-registered lines.
  // quality values are caller-computed and comparable between sources in [0, 1].
  // Returns false for malformed inputs; output is not modified in that case.
  bool fuse(const SourceLine &a, const SourceLine &b, uint32_t *output, int width);

  void reset();

private:
  struct RegionState {
    int selected = -1;
    int challenger = -1;
    unsigned challenger_lines = 0;
  };

  SelectorOptions _options;
  int _width = 0;
  std::vector<RegionState> _regions;
};

}  // namespace kp::fusion
