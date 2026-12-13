#include "fusion_line_runtime.h"

#include <cmath>
#include <cstring>
#include <limits>

namespace kp::fusion {

FusionLineRuntime::FusionLineRuntime(FusionClockCalibration a_to_b,
                                     FusionRuntimeConfig config)
    : _a_to_b(a_to_b), _live_clock(), _use_live_clock_lock(!a_to_b.valid), _config(config),
      _pairer(_a, _b, a_to_b, config.pairing), _selector(config.selector) {
  // A malformed timing policy must fail closed rather than turn fallback into an unbounded wait.
  if (!std::isfinite(_config.max_pair_wait_seconds) || _config.max_pair_wait_seconds < 0)
    _config.max_pair_wait_seconds = 0.003;
  if (!std::isfinite(_config.max_single_age_seconds) || _config.max_single_age_seconds <= 0)
    _config.max_single_age_seconds = 0.050;
  // Reserve selector state before the first decoder callback can be processed.
  _selector.prepare(kFusionLineMaxWidth);
}

FusionLineRuntime::Candidate FusionLineRuntime::candidate(
    const FusionLineRecord *row, bool is_a, double now) const noexcept {
  Candidate out{};
  if (!row || !row->valid || row->width <= 0 || row->width > kFusionLineMaxWidth ||
      !row->samples_valid || !row->hsync_locked || row->holdover ||
      !std::isfinite(row->completion_time_s) || !std::isfinite(now)) return out;

  const double completion = is_a
      ? (_a_to_b.valid ? _a_to_b.to_common(row->completion_time_s)
                       : (_config.allow_unaligned_a_fallback ? row->completion_time_s
                                                             : std::numeric_limits<double>::quiet_NaN()))
      : row->completion_time_s;
  if (!std::isfinite(completion) || completion > now) return out;
  const double age = now - completion;
  if (age > _config.max_single_age_seconds) return out;
  out.row = row;
  out.common_completion_time = completion;
  out.valid = true;
  return out;
}

bool FusionLineRuntime::copy_candidate(const Candidate &c, std::span<uint32_t> output,
                                       FusionRuntimeResult &result,
                                       FusionRuntimeOutput source) noexcept {
  if (!c.valid || !c.row || output.size() < static_cast<std::size_t>(c.row->width)) return false;
  std::copy_n(c.row->pixels.begin(), c.row->width, output.begin());
  result.output = source;
  result.width = c.row->width;
  result.source_age_seconds = 0;  // filled by process()'s caller-time check below
  result.pal = c.row->pal;
  result.field_parity = c.row->field_parity;
  result.field_sequence = c.row->field_sequence;
  result.picture_row = c.row->picture_row;
  result.input_generation = c.row->input_generation;
  result.decoder_generation = c.row->decoder_generation;
  result.source_time_seconds = source == FusionRuntimeOutput::SingleA
      ? (_a_to_b.valid ? _a_to_b.to_common(c.row->source_time_s) : c.row->source_time_s)
      : c.row->source_time_s;
  return true;
}

FusionRuntimeResult FusionLineRuntime::fallback(double now, std::span<uint32_t> output,
                                                bool force) noexcept {
  FusionRuntimeResult result{};
  const auto *ra = _a.front();
  const auto *rb = _b.front();
  const auto discard_unusable = [&](const FusionLineRecord *row, bool is_a,
                                    FusionLineQueue<kQueueCapacity> &queue) {
    if (!row) return;
    const bool malformed = !row->valid || row->width <= 0 ||
        row->width > kFusionLineMaxWidth || !row->samples_valid ||
        !row->hsync_locked || row->holdover || !std::isfinite(row->completion_time_s);
    const double completion = is_a
        ? (_a_to_b.valid ? _a_to_b.to_common(row->completion_time_s)
                         : (_config.allow_unaligned_a_fallback ? row->completion_time_s
                                                               : std::numeric_limits<double>::quiet_NaN()))
        : row->completion_time_s;
    // Keep future rows until their timestamp enters the current clock domain. Permanently
    // unusable or expired rows are removed so they cannot pin newer rows behind them.
    if (malformed || !std::isfinite(completion) || now - completion > _config.max_single_age_seconds) {
      queue.pop();
      ++_diagnostics.stale_fallback_rejections;
    }
  };
  discard_unusable(ra, true, _a);
  discard_unusable(rb, false, _b);
  ra = _a.front();
  rb = _b.front();
  const Candidate a = candidate(ra, true, now);
  const Candidate b = candidate(rb, false, now);

  if (!force) {
    // Give the other independent decoder a short bounded opportunity to complete its row.
    // The source timestamps are not compared here; only calibrated completion times are.
    double oldest = std::numeric_limits<double>::infinity();
    if (a.valid) oldest = std::min(oldest, a.common_completion_time);
    if (b.valid) oldest = std::min(oldest, b.common_completion_time);
    if (!std::isfinite(oldest) || now - oldest < _config.max_pair_wait_seconds) return result;
  }

  if (!a.valid && !b.valid) {
    if (ra || rb) ++_diagnostics.stale_fallback_rejections;
    return result;
  }

  const bool choose_a = a.valid && (!b.valid || a.common_completion_time >= b.common_completion_time);
  const Candidate &chosen = choose_a ? a : b;
  const auto source = choose_a ? FusionRuntimeOutput::SingleA : FusionRuntimeOutput::SingleB;
  if (!copy_candidate(chosen, output, result, source)) return {};
  result.source_age_seconds = now - chosen.common_completion_time;
  if (choose_a) { _a.pop(); ++_diagnostics.fallback_a_rows; }
  else { _b.pop(); ++_diagnostics.fallback_b_rows; }
  return result;
}

FusionRuntimeResult FusionLineRuntime::process(double now, std::span<uint32_t> output) noexcept {
  FusionRuntimeResult none{};
  if (!std::isfinite(now) || output.empty()) {
    ++_diagnostics.no_output_rows;
    return none;
  }

  if (_use_live_clock_lock) {
  // A receiver restart invalidates the learned time mapping as well as queued rows.
  // Flush both sides before attempting to learn from the new stream generations.
  const uint64_t a_epoch = _a.generation_epoch();
  const uint64_t b_epoch = _b.generation_epoch();
  if (a_epoch != _clock_a_epoch || b_epoch != _clock_b_epoch) {
    _clock_a_epoch = a_epoch;
    _clock_b_epoch = b_epoch;
    _live_clock.reset();
    _a.clear_consumer();
    _b.clear_consumer();
  }
  // Acquire the mapping from corresponding completed rows. During acquisition these
  // rows are training data only, so no output is emitted using an assumed offset.
  auto live_calibration = _live_clock.calibration(now);
  if (!live_calibration.valid) {
    const auto *a_head = _a.front();
    const auto *b_head = _b.front();
    if (a_head && b_head) {
      const bool same_identity = a_head->pal == b_head->pal &&
          a_head->field_parity == b_head->field_parity &&
          a_head->picture_row == b_head->picture_row &&
          a_head->pal_v_switched == b_head->pal_v_switched &&
          a_head->width == b_head->width;
      if (same_identity) {
        if (_live_clock.observe(*a_head, *b_head, now)) ++_diagnostics.clock_observations;
        else ++_diagnostics.clock_rejections;
        // Keep the heads available until the calibration decision below. If lock is not
        // ready, fallback() discards the unmappable A row and publishes the valid B row.
      } else {
        ++_diagnostics.clock_rejections;
        if (a_head->pal == b_head->pal &&
            a_head->field_parity == b_head->field_parity &&
            a_head->picture_row != b_head->picture_row) {
          if (a_head->picture_row < b_head->picture_row) _a.pop(); else _b.pop();
        } else {
          _a.pop();
          _b.pop();
        }
      }
    }
    live_calibration = _live_clock.calibration(now);
  } else {
    // Keep the estimator live after acquisition. Observe a new compatible head pair
    // without removing it; the normal pairer still owns output consumption. The
    // estimator's monotonic timestamp/interval gates prevent duplicate or over-rate
    // samples from entering its fixed-size fit window.
    const auto *a_head = _a.front();
    const auto *b_head = _b.front();
    if (a_head && b_head &&
        a_head->pal == b_head->pal &&
        a_head->field_parity == b_head->field_parity &&
        a_head->picture_row == b_head->picture_row &&
        a_head->pal_v_switched == b_head->pal_v_switched &&
        a_head->width == b_head->width) {
      if (_live_clock.observe(*a_head, *b_head, now)) ++_diagnostics.clock_observations;
    }
    live_calibration = _live_clock.calibration(now);
  }
  if (!live_calibration.valid && _a.front() && !_b.front()) {
    // The A decoder can finish its bank before B's decode block is consumed by the
    // shared worker. Retain A's bounded queue until the matching B head is available.
    // In the RTL8812BU topology both raw lanes carry the same host steady-clock bank
    // timestamps, so after the bounded pair wait A may safely provide single-source
    // output even while the differential decoder-path offset is still being learned.
    const auto *a_head = _a.front();
    const double age = now - a_head->completion_time_s;
    if (!_config.allow_unaligned_a_fallback || !std::isfinite(age) ||
        age < _config.max_pair_wait_seconds) return none;
    auto result = fallback(now, output, true);
    if (result.output == FusionRuntimeOutput::None) ++_diagnostics.no_output_rows;
    return result;
  }
  if (!live_calibration.valid) {
    // Never let an expired/uncalibrated A clock be compared with B's clock. Clear the
    // old transform, then keep the established single-source behavior by publishing B.
    _a_to_b = {};
    _pairer.set_clock_calibration({});
    _diagnostics.last_clock_offset_s = 0;
    _diagnostics.last_clock_drift_ppm = 0;
    _diagnostics.last_clock_uncertainty_s = std::numeric_limits<double>::infinity();
    auto result = fallback(now, output, true);
    if (result.output == FusionRuntimeOutput::None) ++_diagnostics.no_output_rows;
    return result;
  }
  _a_to_b = live_calibration;
  _pairer.set_clock_calibration(live_calibration);

  } else {
    _pairer.set_clock_calibration(_a_to_b);
  }

  if (_a_to_b.valid) {
    _diagnostics.last_clock_offset_s = _a_to_b.offset_s;
    _diagnostics.last_clock_drift_ppm = _a_to_b.drift_ppm;
    _diagnostics.last_clock_uncertainty_s = _a_to_b.uncertainty_s;
  }

  FusionLinePair pair{};
  const auto status = _pairer.next(now, pair);
  if (status == FusionPairStatus::Pair) {
    FusionLineProcessResult processed{};
    const bool fused = register_score_and_fuse_pair(
        pair, now, _config.quality, _config.registration, _selector, _workspace,
        std::span<uint32_t>(_staging), processed);
    _diagnostics.last_registration_valid = processed.registration_valid;
    _diagnostics.last_registration_confidence = processed.registration_confidence;
    _diagnostics.last_registration_error = processed.registration_error;

    // If registration/quality fails, stage the freshest eligible member as the safe fallback.
    Candidate a = candidate(pair.a, true, now);
    Candidate b = candidate(pair.b, false, now);
    const bool choose_a = a.valid && (!b.valid || a.common_completion_time >= b.common_completion_time);
    const Candidate &chosen = choose_a ? a : b;
    _diagnostics.last_clock_offset_s = _a_to_b.offset_s;
    _diagnostics.last_clock_drift_ppm = _a_to_b.drift_ppm;
    _diagnostics.last_clock_uncertainty_s = _a_to_b.uncertainty_s;
    _diagnostics.last_pair_skew_s = pair.skew_s;
    _diagnostics.maximum_absolute_pair_skew_s = std::max(
        _diagnostics.maximum_absolute_pair_skew_s, std::abs(pair.skew_s));
    _diagnostics.last_pair_age_a_s = now - pair.common_time_a_s;
    _diagnostics.last_pair_age_b_s = now - pair.common_time_b_s;
    if (pair.a->holdover || pair.b->holdover) ++_diagnostics.holdover_rejections;
    if (!fused && chosen.valid) {
      std::copy_n(chosen.row->pixels.begin(), chosen.row->width, _staging.begin());
    }

    // Never publish the staged row unless the pairer confirms the borrowed pair survived
    // any concurrent generation boundary through the release operation.
    if (!_pairer.consume_pair()) {
      ++_diagnostics.pair_rejections;
      ++_diagnostics.no_output_rows;
      return none;
    }
    if (fused) {
      if (output.size() < static_cast<std::size_t>(pair.a->width) ||
          processed.overlap_x_a < 0 ||
          processed.overlap_x_a + processed.output_width > pair.a->width) {
        ++_diagnostics.no_output_rows;
        return none;
      }
      // Preserve the full decoder width. The registered overlap replaces its aligned region;
      // the non-overlap margins remain from A rather than cropping the FrameSink geometry.
      std::copy_n(pair.a->pixels.begin(), pair.a->width, output.begin());
      std::copy_n(_staging.begin(), processed.output_width,
                  output.begin() + processed.overlap_x_a);
      FusionRuntimeResult result{};
      result.output = FusionRuntimeOutput::Fused;
      result.width = pair.a->width;
      result.pal = pair.b->pal;
      result.field_parity = pair.b->field_parity;
      result.field_sequence = pair.b->field_sequence;
      result.picture_row = pair.b->picture_row;
      result.input_generation = pair.b->input_generation;
      result.decoder_generation = pair.b->decoder_generation;
      result.source_time_seconds = pair.common_time_b_s;
      result.fusion = processed;
      ++_diagnostics.fused_rows;
      return result;
    }
    ++_diagnostics.registration_rejections;
    ++_diagnostics.registration_fallbacks;
    if (chosen.valid && output.size() >= static_cast<std::size_t>(chosen.row->width)) {
      std::copy_n(_staging.begin(), chosen.row->width, output.begin());
      FusionRuntimeResult result{};
      result.output = choose_a ? FusionRuntimeOutput::SingleA : FusionRuntimeOutput::SingleB;
      result.width = chosen.row->width;
      result.source_age_seconds = now - chosen.common_completion_time;
      result.pal = chosen.row->pal;
      result.field_parity = chosen.row->field_parity;
      result.field_sequence = chosen.row->field_sequence;
      result.picture_row = chosen.row->picture_row;
      result.input_generation = chosen.row->input_generation;
      result.decoder_generation = chosen.row->decoder_generation;
      result.source_time_seconds = chosen.row->source_time_s;
      if (choose_a) ++_diagnostics.fallback_a_rows;
      else ++_diagnostics.fallback_b_rows;
      return result;
    }
    ++_diagnostics.no_output_rows;
    return none;
  }

  if (status == FusionPairStatus::DroppedMismatch) ++_diagnostics.mismatch_rejections;
  else if (status == FusionPairStatus::DroppedSkew) ++_diagnostics.skew_rejections;
  else if (status == FusionPairStatus::InvalidClock) ++_diagnostics.invalid_clock_rejections;
  if (status != FusionPairStatus::NeedMore) ++_diagnostics.pair_rejections;
  const auto *a_head = _a.front();
  const auto *b_head = _b.front();
  auto result = fallback(now, output, status != FusionPairStatus::NeedMore);
  if (result.output != FusionRuntimeOutput::None && status == FusionPairStatus::NeedMore)
    ++_diagnostics.fallback_wait_expiries;
  if (result.output == FusionRuntimeOutput::None && status != FusionPairStatus::NeedMore && (a_head || b_head))
    ++_diagnostics.fallback_without_eligible_source;
  if (result.output == FusionRuntimeOutput::None) ++_diagnostics.no_output_rows;
  return result;
}

}  // namespace kp::fusion
