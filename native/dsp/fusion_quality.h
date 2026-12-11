// SDR FPV: low-cost quality estimates for already-decoded, registered analog video lines.
// Scores are initial engineering heuristics, not calibrated receiver-quality measurements.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace kp::fusion {

struct LineQualityMetadata {
  bool samples_valid = false;
  bool identity_valid = false;
  bool registration_valid = false;
  bool sync_locked = false;
  bool holdover = false;
  bool colour_valid = false;
  bool pal = false;
  bool pal_v_switch_compatible = true;
};

struct RegionQuality {
  float score = 0.0f;  // finite [0,1]; meaningful only when eligible is true
  bool eligible = false;
};

struct QualityOptions {
  int region_pixels = 4;
  bool require_colour = true;
};

// Score one decoded RGBX row. Pixel memory order is R,G,B,X (the decoder's Frame contract).
// Registration, row correspondence and PAL V-switch compatibility are hard caller-supplied gates;
// this function does not infer cross-receiver alignment from local decoder counters.
// output must contain ceil(pixels.size()/region_pixels) entries. Returns false for malformed input
// and leaves output unchanged. RSSI is deliberately not an input.
bool score_line_regions(std::span<const uint32_t> pixels,
                        const LineQualityMetadata &metadata,
                        const QualityOptions &options,
                        std::span<RegionQuality> output) noexcept;

}  // namespace kp::fusion
