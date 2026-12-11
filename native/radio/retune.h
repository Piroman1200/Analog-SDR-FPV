// SDR FPV: deterministic planning, ranking and lifecycle for a one-shot local analog-video retune.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace kp {

struct RetuneCandidate {
  double frequency_hz = 0.0;
  bool usable_video = false;
  uint32_t decoded_frames = 0;
  float static_noise = 1.0f;   // normalized [0,1], lower is cleaner
  float lock_fraction = 0.0f;  // normalized [0,1]
  float sync_snr_db = 0.0f;
  bool colour_valid = false;   // supporting evidence, not a hard gate
  float burst_error_rad = 0.0f;
};

struct RetuneRank {
  std::size_t candidate_index = 0;
  float score = 0.0f;
};

// Returns a low-to-high sweep plan, centred on centre_hz and bounded by both
// centre_hz ± half_range_hz and the receiver's absolute tuning limits.
// Frequencies are placed on a step grid relative to centre_hz; centre is included once.
// Invalid/non-finite parameters return an empty plan.
std::vector<double> local_retune_plan(double centre_hz, double half_range_hz,
                                      double step_hz, double min_hz,
                                      double max_hz);

// Robust per-line estimate of high-frequency luma static from decoded RGBX pixels.
// Returns normalized [0,1], where lower is cleaner. Invalid/short lines return 1.
float decoded_line_static_noise(std::span<const uint32_t> pixels) noexcept;

// A candidate must contain decoded video and a usable sync lock. RSSI is intentionally
// absent: a strong carrier without a stable picture cannot win. Scores are heuristic
// and intended for deterministic replay tuning, not calibrated RF measurements.
std::optional<RetuneRank> best_retune_candidate(std::span<const RetuneCandidate> candidates) noexcept;

enum class RetuneSessionState { Idle, Measuring, TuneBest, RestoreOriginal, Finished };

struct RetuneSessionAction {
  bool tune = false;             // false means no frequency change is requested
  double frequency_hz = 0.0;     // target when tune is true
  bool finished = false;         // session has selected a result or completed restoration
  bool selected_candidate = false;
  bool cancelled = false;
};

// DSP-independent lifecycle for the one-shot sweep. The caller tunes to current_frequency(),
// waits for a bounded decoder measurement window, submits exactly one result, then calls
// advance(). A missing usable candidate or cancellation explicitly requests restoration.
class RetuneSession {
public:
  bool start(double original_hz, std::vector<double> plan);
  std::optional<double> current_frequency() const noexcept;
  bool submit(const RetuneCandidate &candidate);
  RetuneSessionAction advance() noexcept;
  RetuneSessionAction cancel() noexcept;
  bool confirm_final_tune() noexcept;
  bool confirm_restored() noexcept;

  RetuneSessionState state() const noexcept { return _state; }
  double original_frequency() const noexcept { return _original_hz; }
  bool cancelled() const noexcept { return _cancelled; }
  const std::vector<RetuneCandidate> &candidates() const noexcept { return _candidates; }

private:
  RetuneSessionAction restore(bool cancelled) noexcept;

  RetuneSessionState _state = RetuneSessionState::Idle;
  double _original_hz = 0.0;
  std::vector<double> _plan;
  std::vector<RetuneCandidate> _candidates;
  std::size_t _at = 0;
  bool _submitted = false;
  bool _cancelled = false;
};

}  // namespace kp
