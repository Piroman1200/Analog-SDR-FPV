// SDR FPV: low-cost quality estimates for already-decoded, registered analog video lines.
// Scores are initial engineering heuristics, not calibrated receiver-quality measurements.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace kp::fusion { class RegionSelector; }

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
  bool pal_v_switched = false;
  bool source_line_time_valid = false;
  double source_line_time_seconds = 0.0;
  double holdover_age_seconds = 0.0;  // time since the last direct hsync lock
  int field_parity = -1;
  int64_t picture_row = -1;
};

struct RegionQuality {
  float score = 0.0f;  // finite [0,1]; meaningful only when eligible is true
  bool eligible = false;
};

struct QualityOptions {
  int region_pixels = 4;
  bool require_colour = true;
  double now_seconds = 0.0;               // same monotonic clock domain as source_line_time_seconds
  double max_line_age_seconds = 0.050;    // initial freshness bound; tune from replay
  double max_holdover_age_seconds = 0.050; // initial holdover bound; tune from replay
  // Small positive timestamp skew can arise from independent line-time estimates.
  // This is a validity tolerance only; it does not extend stale-line lifetime.
  double max_future_skew_seconds = 0.00007;
};

// Score one decoded RGBX row. Pixel memory order is R,G,B,X (the decoder's Frame contract).
// Registration, row correspondence and PAL V-switch compatibility are caller-supplied gates;
// use score_line_pair_regions when both registered source rows are available.
// output must contain ceil(pixels.size()/region_pixels) entries. Returns false for malformed input
// and leaves output unchanged. RSSI is deliberately not an input.
bool score_line_regions(std::span<const uint32_t> pixels,
                        const LineQualityMetadata &metadata,
                        const QualityOptions &options,
                        std::span<RegionQuality> output) noexcept;

// Score two already-registered candidate rows. Standard, field parity and picture-row correspondence
// are checked as a pair; local field sequence/line counters are intentionally not compared.
// A metadata mismatch is a successful evaluation with both outputs ineligible. False means malformed
// spans/options and leaves both outputs unchanged. The two output spans must not overlap.
bool score_line_pair_regions(std::span<const uint32_t> pixels_a,
                             const LineQualityMetadata &metadata_a,
                             std::span<const uint32_t> pixels_b,
                             const LineQualityMetadata &metadata_b,
                             const QualityOptions &options,
                             std::span<RegionQuality> output_a,
                             std::span<RegionQuality> output_b) noexcept;

// Caller-owned scratch for score_and_fuse_lines. All spans need one entry per region.
// Reuse this workspace for successive rows; the six spans must not overlap.
struct RegionFusionWorkspace {
  std::span<RegionQuality> scores_a, scores_b;
  std::span<float> quality_a, quality_b;
  std::span<uint8_t> eligible_a, eligible_b;
};

// Score two already-registered rows and feed the result into the existing stateful selector.
// Pairing, source identity and horizontal registration remain caller-owned.
// No dynamic allocation. Malformed input or short scratch spans leave output unchanged.
bool score_and_fuse_lines(RegionSelector &selector,
                          std::span<const uint32_t> pixels_a,
                          const LineQualityMetadata &metadata_a,
                          std::span<const uint32_t> pixels_b,
                          const LineQualityMetadata &metadata_b,
                          const QualityOptions &options,
                          RegionFusionWorkspace workspace,
                          std::span<uint32_t> output);

}  // namespace kp::fusion
