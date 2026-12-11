#include "retune.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace kp {
namespace {
bool finite(double x) noexcept { return std::isfinite(x); }
float clamp01(float x) noexcept { return std::clamp(x, 0.0f, 1.0f); }
}

std::vector<double> local_retune_plan(double centre_hz, double half_range_hz,
                                      double step_hz, double min_hz,
                                      double max_hz) {
  if (!finite(centre_hz) || !finite(half_range_hz) || !finite(step_hz) ||
      !finite(min_hz) || !finite(max_hz) || half_range_hz < 0.0 ||
      step_hz <= 0.0 || min_hz > max_hz || centre_hz < min_hz ||
      centre_hz > max_hz)
    return {};

  const long double low = std::max(static_cast<long double>(min_hz),
      static_cast<long double>(centre_hz) - static_cast<long double>(half_range_hz));
  const long double high = std::min(static_cast<long double>(max_hz),
      static_cast<long double>(centre_hz) + static_cast<long double>(half_range_hz));
  const long double step = static_cast<long double>(step_hz);
  const long double centre = static_cast<long double>(centre_hz);
  const long double below = std::floor((centre - low) / step);
  const long double above = std::floor((high - centre) / step);
  if (below + above > 100000.0L) return {};  // defensive bound against accidental unbounded plans

  std::vector<double> plan;
  plan.reserve(static_cast<std::size_t>(below + above) + 1);
  for (long long i = -static_cast<long long>(below); i <= static_cast<long long>(above); ++i) {
    const long double hz = centre + static_cast<long double>(i) * step;
    if (hz >= low && hz <= high && hz >= min_hz && hz <= max_hz)
      plan.push_back(static_cast<double>(hz));
  }
  return plan;
}

float decoded_line_static_noise(std::span<const uint32_t> pixels) noexcept {
  if (pixels.size() < 3) return 1.0f;

  // RGBX is R,G,B,X bytes (0xXXBBGGRR on the little-endian decoder targets).
  // Curvature is in [0,510]; two-value bins retain useful resolution while halving
  // the histogram footprint and the work needed to find its median.
  std::array<uint32_t, 256> histogram{};
  const auto luma = [](uint32_t p) noexcept {
    const int r = static_cast<int>(p & 0xffu);
    const int g = static_cast<int>((p >> 8) & 0xffu);
    const int b = static_cast<int>((p >> 16) & 0xffu);
    return (77 * r + 150 * g + 29 * b) >> 8;
  };

  // Sample every other centre pixel. Reuse the previous triplet's final luma
  // instead of recalculating all three lumas for every curvature measurement.
  int y0 = luma(pixels[0]);
  int y1 = luma(pixels[1]);
  int y2 = luma(pixels[2]);
  uint32_t count = 0;
  for (std::size_t x = 1; x + 1 < pixels.size(); x += 2) {
    const int curvature = std::abs(y0 - 2 * y1 + y2);
    ++histogram[static_cast<std::size_t>(curvature >> 1)];
    ++count;

    if (x + 3 < pixels.size()) {
      y0 = y2;
      y1 = luma(pixels[x + 2]);
      y2 = luma(pixels[x + 3]);
    }
  }

  const uint32_t middle = count / 2;
  uint32_t seen = 0;
  for (std::size_t bucket = 0; bucket < histogram.size(); ++bucket) {
    seen += histogram[bucket];
    if (seen > middle) return clamp01(static_cast<float>(bucket * 2) / 128.0f);
  }
  return 1.0f;
}

std::optional<RetuneRank> best_retune_candidate(std::span<const RetuneCandidate> candidates) noexcept {
  std::optional<RetuneRank> best;
  float best_noise = std::numeric_limits<float>::infinity();
  float best_lock = -1.0f;
  float best_sync = -std::numeric_limits<float>::infinity();

  for (std::size_t i = 0; i < candidates.size(); ++i) {
    const auto &c = candidates[i];
    if (!finite(c.frequency_hz) || c.frequency_hz <= 0.0 ||
        !c.usable_video || c.decoded_frames == 0 ||
        !std::isfinite(c.static_noise) || c.static_noise < 0.0f || c.static_noise > 1.0f ||
        !std::isfinite(c.lock_fraction) || c.lock_fraction < 0.0f || c.lock_fraction > 1.0f ||
        !std::isfinite(c.sync_snr_db) || !std::isfinite(c.burst_error_rad))
      continue;

    const float noise = c.static_noise;
    const float lock = c.lock_fraction;
    const float sync = clamp01(c.sync_snr_db / 20.0f);
    const float colour = c.colour_valid ? clamp01(1.0f - std::abs(c.burst_error_rad) / 1.2f) : 0.0f;
    // Static is the dominant criterion; lock continuity and sync quality guard against
    // choosing a deceptively quiet but unstable/noisy-to-black picture.
    const float score = clamp01(0.60f * (1.0f - noise) + 0.25f * lock +
                                0.10f * sync + 0.05f * colour);
    if (!best || score > best->score ||
        (score == best->score && (noise < best_noise ||
         (noise == best_noise && (lock > best_lock ||
          (lock == best_lock && sync > best_sync)))))) {
      best = RetuneRank{i, score};
      best_noise = noise;
      best_lock = lock;
      best_sync = sync;
    }
  }
  return best;
}

bool RetuneSession::start(double original_hz, std::vector<double> plan) {
  if ((_state != RetuneSessionState::Idle && _state != RetuneSessionState::Finished) ||
      !finite(original_hz) || original_hz <= 0.0 || plan.empty())
    return false;

  bool centre_found = false;
  double previous = 0.0;
  for (double hz : plan) {
    if (!finite(hz) || hz <= 0.0 || (previous > 0.0 && hz <= previous)) return false;
    if (std::abs(hz - original_hz) <= 1.0) centre_found = true;
    previous = hz;
  }
  if (!centre_found) return false;

  _original_hz = original_hz;
  _plan = std::move(plan);
  _candidates.clear();
  _at = 0;
  _submitted = false;
  _cancelled = false;
  _state = RetuneSessionState::Measuring;
  return true;
}

std::optional<double> RetuneSession::current_frequency() const noexcept {
  if (_state != RetuneSessionState::Measuring || _at >= _plan.size()) return std::nullopt;
  return _plan[_at];
}

bool RetuneSession::submit(const RetuneCandidate &candidate) {
  const auto current = current_frequency();
  if (!current || _submitted || !finite(candidate.frequency_hz) ||
      std::abs(candidate.frequency_hz - *current) > 1.0)
    return false;
  _candidates.push_back(candidate);
  _submitted = true;
  return true;
}

RetuneSessionAction RetuneSession::restore(bool was_cancelled) noexcept {
  _state = RetuneSessionState::RestoreOriginal;
  _cancelled = was_cancelled;
  return {true, _original_hz, false, false, was_cancelled};
}

RetuneSessionAction RetuneSession::advance() noexcept {
  if (_state != RetuneSessionState::Measuring || !_submitted) return {};
  _submitted = false;
  if (++_at < _plan.size()) return {true, _plan[_at], false, false, false};

  const auto best = best_retune_candidate(_candidates);
  if (!best) return restore(false);
  _state = RetuneSessionState::TuneBest;
  return {true, _candidates[best->candidate_index].frequency_hz, false, true, false};
}

RetuneSessionAction RetuneSession::cancel() noexcept {
  if (_state != RetuneSessionState::Measuring && _state != RetuneSessionState::TuneBest) return {};
  return restore(true);
}

bool RetuneSession::confirm_final_tune() noexcept {
  if (_state != RetuneSessionState::TuneBest) return false;
  _state = RetuneSessionState::Finished;
  return true;
}

bool RetuneSession::confirm_restored() noexcept {
  if (_state != RetuneSessionState::RestoreOriginal) return false;
  _state = RetuneSessionState::Finished;
  return true;
}

}  // namespace kp
