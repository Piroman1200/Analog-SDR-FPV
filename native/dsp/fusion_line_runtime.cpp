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
    const FusionLineRecord *row, double now) const noexcept {
  Candidate out{};
  if (!row || !row->valid || row->width <= 0 || row->width > kFusionLineMaxWidth ||
      !row->samples_valid || !row->hsync_locked || row->holdover ||
      !std::isfinite(row->completion_time_s) || !std::isfinite(now)) return out;

  const double completion = row->arrival_time_s;  // common host clock, independent of source clock calibration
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
  result.source_time_seconds = c.row->arrival_time_s;  // single-source output time is always host-monotonic
  return true;
}

void FusionLineRuntime::remember_output(const FusionRuntimeResult &result,
                                        std::span<const uint32_t> pixels,
                                        bool from_b) noexcept {
  if (result.output == FusionRuntimeOutput::None || result.width <= 0 ||
      result.width > kFusionLineMaxWidth || pixels.size() < static_cast<std::size_t>(result.width)) return;
  std::copy_n(pixels.begin(), result.width, _last_output_pixels.begin());
  _last_output_result = result;
  _last_output_from_b = from_b;
  _has_last_output = true;
}

bool FusionLineRuntime::hold_previous_row(const FusionRuntimeResult &next_row, double now,
                                          std::span<uint32_t> output,
                                          FusionRuntimeResult &held) noexcept {
  if (!_has_last_output || next_row.width <= 0 ||
      next_row.width != _last_output_result.width ||
      next_row.pal != _last_output_result.pal ||
      next_row.field_parity != _last_output_result.field_parity ||
      next_row.field_sequence != _last_output_result.field_sequence ||
      next_row.input_generation != _last_output_result.input_generation ||
      next_row.decoder_generation != _last_output_result.decoder_generation ||
      next_row.picture_row != _last_output_result.picture_row + 1 ||
      !std::isfinite(next_row.source_time_seconds) ||
      !std::isfinite(_last_output_result.source_time_seconds) ||
      !std::isfinite(now) || now < _last_output_result.source_time_seconds ||
      output.size() < static_cast<std::size_t>(next_row.width)) return false;
  std::copy_n(_last_output_pixels.begin(), next_row.width, output.begin());
  held = next_row;
  held.output = FusionRuntimeOutput::Held;
  held.source_time_seconds = _last_output_result.source_time_seconds;
  held.source_age_seconds = now - held.source_time_seconds;
  held.fusion = {};
  note_output_row(held);
  if (_diagnostics_enabled) ++_diagnostics.held_rows;
  remember_output(held, std::span<const uint32_t>(output.data(), static_cast<std::size_t>(held.width)), true);
  return true;
}

void FusionLineRuntime::note_output_row(FusionRuntimeResult &result) noexcept {
  if (result.output == FusionRuntimeOutput::None || result.picture_row < 0) return;
  const int field_rows = result.pal ? 288 : 242;
  const bool same_stream = _output_field_active && result.pal == _output_pal &&
      result.input_generation == _output_input_generation;
  const bool row_zero_restart = result.picture_row == 0 && same_stream;
  const double field_period_s = result.pal ? 0.020 : (1.0 / 59.94);
  const bool sequence_advanced = result.decoder_generation == _output_decoder_generation &&
      result.field_sequence != 0 && _output_field_sequence != 0 &&
      result.field_sequence != _output_field_sequence;
  const bool time_advanced = _output_field_start_time_valid &&
      std::isfinite(result.source_time_seconds) &&
      result.source_time_seconds - _output_field_start_time >= field_period_s * 0.75;
  const bool parity_advanced_same_decoder = result.field_parity != _output_field_parity &&
      result.decoder_generation == _output_decoder_generation;
  const bool new_field = !_output_field_active || !same_stream ||
      (row_zero_restart && (sequence_advanced || time_advanced || parity_advanced_same_decoder));

  if (new_field) {
    if (result.picture_row != 0) {
      _output_field_active = false;
      _fallback_source_locked = false;
      return;
    }
    _output_field_active = true;
    _output_pal = result.pal;
    _output_field_parity = result.field_parity;
    _output_input_generation = result.input_generation;
    _output_field_start_time = result.source_time_seconds;
    _output_field_start_time_valid = std::isfinite(result.source_time_seconds);
    _output_field_sequence = result.field_sequence;
    _output_decoder_generation = result.decoder_generation;
    _output_next_row = 1;
    return;
  }

  // The selected source may change its local parity during a field. Keep the output
  // parity from row zero; a repeated row zero from the other decoder is still a duplicate.
  result.field_parity = _output_field_parity;
  if (result.picture_row == 0) return;
  if (result.picture_row == _output_next_row) {
    ++_output_next_row;
  } else if (result.picture_row > _output_next_row &&
             result.picture_row - _output_next_row <= 32) {
    // The decoder may omit a small number of rows while re-phasing its line grid.
    // The frame assembler fills this bounded gap; do not abandon the whole field here.
    _output_next_row = static_cast<int>(result.picture_row) + 1;
  } else if (result.picture_row < _output_next_row) {
    // Duplicate/late rows are ignored without losing the active output-field identity.
    return;
  } else {
    _output_field_active = false;
    _fallback_source_locked = false;
    return;
  }
  if (_output_next_row >= field_rows) {
    _output_field_active = false;
    _fallback_source_locked = false;
  }
}

void FusionLineRuntime::record_contribution(double now_seconds, uint64_t a_pixels,
                                                   uint64_t b_pixels) noexcept {
  if (!std::isfinite(now_seconds) || now_seconds < 0.0) return;
  constexpr int64_t kBuckets = static_cast<int64_t>(kContributionBuckets);
  const int64_t slot = static_cast<int64_t>(std::floor(now_seconds * 100.0));
  const int64_t oldest_slot = slot - (kBuckets - 1);
  if (_next_contribution_slot < 0) _next_contribution_slot = std::max<int64_t>(0, oldest_slot);
  while (_next_contribution_slot < oldest_slot) {
    auto &expired = _contribution_buckets[static_cast<std::size_t>(_next_contribution_slot % kBuckets)];
    if (expired.slot == _next_contribution_slot) {
      _diagnostics.window_a_pixels -= expired.a_pixels;
      _diagnostics.window_b_pixels -= expired.b_pixels;
      _diagnostics.window_quality_a_sum -= expired.quality_a_sum;
      _diagnostics.window_quality_b_sum -= expired.quality_b_sum;
      _diagnostics.window_quality_gain_sum -= expired.quality_gain_sum;
      _diagnostics.window_quality_a_samples -= expired.quality_a_samples;
      _diagnostics.window_quality_b_samples -= expired.quality_b_samples;
      _diagnostics.window_quality_gain_samples -= expired.quality_gain_samples;
      _diagnostics.window_both_usable_percent_sum -= expired.both_usable_percent_sum;
      _diagnostics.window_both_usable_samples -= expired.both_usable_samples;
      expired = ContributionBucket{};
    }
    ++_next_contribution_slot;
  }
  auto &bucket = _contribution_buckets[static_cast<std::size_t>(slot % kBuckets)];
  if (bucket.slot != slot) {
    // Normally the expiry loop has already cleared this slot. Keep the totals sound if
    // the monotonic clock advances by more than one full window between calls.
    if (bucket.slot >= 0) {
      _diagnostics.window_a_pixels -= bucket.a_pixels;
      _diagnostics.window_b_pixels -= bucket.b_pixels;
      _diagnostics.window_quality_a_sum -= bucket.quality_a_sum;
      _diagnostics.window_quality_b_sum -= bucket.quality_b_sum;
      _diagnostics.window_quality_gain_sum -= bucket.quality_gain_sum;
      _diagnostics.window_quality_a_samples -= bucket.quality_a_samples;
      _diagnostics.window_quality_b_samples -= bucket.quality_b_samples;
      _diagnostics.window_quality_gain_samples -= bucket.quality_gain_samples;
      _diagnostics.window_both_usable_percent_sum -= bucket.both_usable_percent_sum;
      _diagnostics.window_both_usable_samples -= bucket.both_usable_samples;
    }
    bucket = ContributionBucket{slot, 0, 0};
  }
  bucket.a_pixels += a_pixels;
  bucket.b_pixels += b_pixels;
  _diagnostics.window_a_pixels += a_pixels;
  _diagnostics.window_b_pixels += b_pixels;
}

void FusionLineRuntime::record_quality(double now_seconds, const FusionLineProcessResult &result) noexcept {
  if (!std::isfinite(now_seconds) || now_seconds < 0.0) return;
  const int64_t slot = static_cast<int64_t>(std::floor(now_seconds * 100.0));
  auto &bucket = _contribution_buckets[static_cast<std::size_t>(slot % static_cast<int64_t>(kContributionBuckets))];
  if (bucket.slot != slot) return;  // record_contribution() owns expiry and slot initialization.
  if (result.source_quality_a_valid) {
    bucket.quality_a_sum += result.source_quality_a;
    ++bucket.quality_a_samples;
    _diagnostics.window_quality_a_sum += result.source_quality_a;
    ++_diagnostics.window_quality_a_samples;
  }
  if (result.source_quality_b_valid) {
    bucket.quality_b_sum += result.source_quality_b;
    ++bucket.quality_b_samples;
    _diagnostics.window_quality_b_sum += result.source_quality_b;
    ++_diagnostics.window_quality_b_samples;
  }
  if (result.source_quality_a_valid || result.source_quality_b_valid) {
    bucket.quality_gain_sum += result.quality_gain;
    ++bucket.quality_gain_samples;
    _diagnostics.window_quality_gain_sum += result.quality_gain;
    ++_diagnostics.window_quality_gain_samples;
  }
  // Every paired-row attempt contributes to this denominator. A failed registration or
  // quality gate therefore counts as a row where both sources were not jointly usable.
  bucket.both_usable_percent_sum += result.quality_regions > 0 ? result.both_usable_percent : 0.0;
  ++bucket.both_usable_samples;
  _diagnostics.window_both_usable_percent_sum += result.quality_regions > 0 ? result.both_usable_percent : 0.0;
  ++_diagnostics.window_both_usable_samples;
}

void FusionLineRuntime::reset_diagnostics() noexcept {
  const auto live = _diagnostics;
  _diagnostics = FusionRuntimeDiagnostics{};
  _diagnostics.window_a_pixels = live.window_a_pixels;
  _diagnostics.window_b_pixels = live.window_b_pixels;
  _diagnostics.window_quality_a_sum = live.window_quality_a_sum;
  _diagnostics.window_quality_b_sum = live.window_quality_b_sum;
  _diagnostics.window_quality_gain_sum = live.window_quality_gain_sum;
  _diagnostics.window_quality_a_samples = live.window_quality_a_samples;
  _diagnostics.window_quality_b_samples = live.window_quality_b_samples;
  _diagnostics.window_quality_gain_samples = live.window_quality_gain_samples;
  _diagnostics.window_both_usable_percent_sum = live.window_both_usable_percent_sum;
  _diagnostics.window_both_usable_samples = live.window_both_usable_samples;
  _diagnostics.last_pair_skew_s = live.last_pair_skew_s;
  _diagnostics.last_clock_uncertainty_s = live.last_clock_uncertainty_s;
  _diagnostics.last_clock_uncertainty_valid = live.last_clock_uncertainty_valid;
  _diagnostics.last_registration_valid = live.last_registration_valid;
  _diagnostics.last_registration_confidence = live.last_registration_confidence;
  _a.reset_diagnostics();
  _b.reset_diagnostics();
  set_diagnostics_enabled(true);
}

FusionRuntimeResult FusionLineRuntime::fallback(double now, std::span<uint32_t> output,
                                                bool force, uint64_t expected_a_epoch,
                                                uint64_t expected_b_epoch) noexcept {
  FusionRuntimeResult none{};
  auto discard_unusable = [&](FusionLineQueue<kQueueCapacity> &queue) {
    const auto *row = queue.front();
    if (!row) return;
    const bool malformed = !row->valid || row->width <= 0 ||
        row->width > kFusionLineMaxWidth || !row->samples_valid ||
        !row->hsync_locked || row->holdover || !std::isfinite(row->completion_time_s);
    const double completion = row->arrival_time_s;
    if (malformed || !std::isfinite(completion) ||
        (completion <= now && now - completion > _config.max_single_age_seconds)) {
      queue.pop();
      if (_diagnostics_enabled) ++_diagnostics.stale_fallback_rejections;
    }
  };
  discard_unusable(_a);
  discard_unusable(_b);

  auto starts_new_output_field = [&](const FusionLineRecord *row) {
    if (!row || !_output_field_active || row->picture_row != 0 ||
        row->pal != _output_pal || row->input_generation != _output_input_generation) return false;
    const double field_period_s = row->pal ? 0.020 : (1.0 / 59.94);
    const bool sequence_advanced = row->decoder_generation == _output_decoder_generation &&
        row->field_sequence != 0 && _output_field_sequence != 0 &&
        row->field_sequence != _output_field_sequence;
    const bool time_advanced = _output_field_start_time_valid &&
        std::isfinite(row->arrival_time_s) &&
        row->arrival_time_s - _output_field_start_time >= field_period_s * 0.75;
    const bool parity_advanced_same_decoder = row->field_parity != _output_field_parity &&
        row->decoder_generation == _output_decoder_generation;
    return sequence_advanced || time_advanced || parity_advanced_same_decoder;
  };
  auto same_output_field = [&](const FusionLineRecord *row) {
    // Source-local parity can differ after an A/B switch; a real row-zero field boundary
    // is detected separately using sequence progression or the common arrival clock.
    return row && _output_field_active && row->pal == _output_pal &&
        row->input_generation == _output_input_generation && !starts_new_output_field(row);
  };
  auto owned_queue = [&]() -> FusionLineQueue<kQueueCapacity> & {
    return _fallback_source_a ? _a : _b;
  };
  auto other_queue = [&]() -> FusionLineQueue<kQueueCapacity> & {
    return _fallback_source_a ? _b : _a;
  };

  if (_fallback_source_locked && _output_field_active) {
    auto &owned = owned_queue();
    const auto *row = owned.front();
    if (row && same_output_field(row) && row->picture_row == _output_next_row) {
      // Keep the current lane while it can provide the exact next row.
      auto &other = other_queue();
      while (const auto *other_row = other.front()) {
        if (same_output_field(other_row) || other_row->picture_row != 0) {
          other.pop();
          continue;
        }
        break;
      }
    } else {
      // The current lane stalled or lost this row. Permit the other lane to take over,
      // but only if it has this exact field/row identity; never jump forward or backward.
      _fallback_source_locked = false;
      if (row && same_output_field(row) && row->picture_row < _output_next_row) owned.pop();
      else if (row && !same_output_field(row) && row->picture_row != 0) owned.pop();
    }
  }

  // If the previous field lost rows, recover at the next clean row-zero boundary
  // instead of waiting forever for an identity that can no longer be completed.
  if (_output_field_active) {
    const auto *a_head = _a.front();
    const auto *b_head = _b.front();
    const bool next_a = a_head && a_head->picture_row == 0 && !same_output_field(a_head);
    const bool next_b = b_head && b_head->picture_row == 0 && !same_output_field(b_head);
    if (next_a || next_b) {
      _output_field_active = false;
      _fallback_source_locked = false;
    }
  }

  auto matches_expected = [&](const FusionLineRecord *row) {
    if (!_output_field_active || starts_new_output_field(row)) return row && row->picture_row == 0;
    return same_output_field(row) && row->picture_row >= _output_next_row &&
        row->picture_row - _output_next_row <= 32;
  };
  if (_output_field_active) {
    while (const auto *row = _a.front()) {
      if (same_output_field(row) && row->picture_row < _output_next_row) { _a.pop(); continue; }
      break;
    }
    while (const auto *row = _b.front()) {
      if (same_output_field(row) && row->picture_row < _output_next_row) { _b.pop(); continue; }
      break;
    }
  } else {
    while (const auto *row = _a.front()) { if (row->picture_row == 0) break; _a.pop(); }
    while (const auto *row = _b.front()) { if (row->picture_row == 0) break; _b.pop(); }
  }

  const auto *ra = _a.front();
  const auto *rb = _b.front();
  const Candidate a = matches_expected(ra) ? candidate(ra, now) : Candidate{};
  const Candidate b = matches_expected(rb) ? candidate(rb, now) : Candidate{};
  if (!force) {
    double oldest = std::numeric_limits<double>::infinity();
    if (a.valid) oldest = std::min(oldest, a.common_completion_time);
    if (b.valid) oldest = std::min(oldest, b.common_completion_time);
    if (!std::isfinite(oldest) || now - oldest < _config.max_pair_wait_seconds) return none;
  }
  if (!a.valid && !b.valid) return none;

  const bool choose_a = a.valid && (!b.valid || a.common_completion_time >= b.common_completion_time);
  const Candidate &chosen = choose_a ? a : b;
  if (output.size() < static_cast<std::size_t>(chosen.row->width)) return none;
  FusionRuntimeResult result{};
  if (!copy_candidate(chosen, std::span<uint32_t>(_staging), result,
      choose_a ? FusionRuntimeOutput::SingleA : FusionRuntimeOutput::SingleB)) return none;
  if (_a.generation_epoch() != expected_a_epoch || _b.generation_epoch() != expected_b_epoch) return none;
  auto &queue = choose_a ? _a : _b;
  if (!queue.pop_if_generation_epoch(choose_a ? expected_a_epoch : expected_b_epoch) ||
      _a.generation_epoch() != expected_a_epoch || _b.generation_epoch() != expected_b_epoch) return {};
  std::copy_n(_staging.begin(), result.width, output.begin());
  result.source_age_seconds = now - chosen.common_completion_time;
  _fallback_source_locked = true;
  _fallback_source_a = choose_a;
  note_output_row(result);
  if (choose_a) {
    if (_diagnostics_enabled) ++_diagnostics.fallback_a_rows;
    if (_diagnostics_enabled) _diagnostics.fallback_a_pixels += static_cast<uint64_t>(result.width);
  } else {
    if (_diagnostics_enabled) ++_diagnostics.fallback_b_rows;
    if (_diagnostics_enabled) _diagnostics.fallback_b_pixels += static_cast<uint64_t>(result.width);
  }
  record_contribution(now, choose_a ? static_cast<uint64_t>(result.width) : 0,
                      choose_a ? 0 : static_cast<uint64_t>(result.width));
  remember_output(result, std::span<const uint32_t>(output.data(), static_cast<std::size_t>(result.width)), !choose_a);
  return result;
}

FusionRuntimeResult FusionLineRuntime::process(double now, std::span<uint32_t> output) noexcept {
  record_contribution(now, 0, 0);  // expire old samples even when this call emits no row
  FusionRuntimeResult none{};
  if (!std::isfinite(now) || output.empty()) {
    if (_diagnostics_enabled) ++_diagnostics.invalid_process_calls;
    return none;
  }

  const uint64_t process_a_epoch = _a.generation_epoch();
  const uint64_t process_b_epoch = _b.generation_epoch();

  if (_use_live_clock_lock) {
  // A receiver restart invalidates the learned time mapping as well as queued rows.
  // Flush both sides before attempting to learn from the new stream generations.
  const uint64_t a_epoch = process_a_epoch;
  const uint64_t b_epoch = process_b_epoch;
  if (a_epoch != _clock_a_epoch || b_epoch != _clock_b_epoch) {
    _clock_a_epoch = a_epoch;
    _clock_b_epoch = b_epoch;
    _live_clock.reset();
    _output_field_active = false;
    _fallback_source_locked = false;
    _output_next_row = 0;
    _output_field_start_time_valid = false;
    _output_field_sequence = 0;
    _output_decoder_generation = 0;
    if (_diagnostics_enabled) _diagnostics.epoch_change_drops += static_cast<uint64_t>(_a.size() + _b.size());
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
          a_head->width == b_head->width;
      if (same_identity) {
        const bool clock_observed = _live_clock.observe(*a_head, *b_head, now);
        if (_diagnostics_enabled) {
          if (clock_observed) ++_diagnostics.clock_observations;
          else ++_diagnostics.clock_rejections;
        }
        // Until the relative source-clock mapping is trustworthy, never pass these
        // timestamps to the pairer. Still advance both matching queue heads together:
        // publishing only one and popping only that lane would permanently offset the
        // queues, so subsequent rows could no longer train the clock estimator.
        live_calibration = _live_clock.calibration(now);
        if (!live_calibration.valid) {
          // A callback timestamp in the future is not stale; wait for the host clock
          // to catch up rather than dropping a row that may become eligible.
          if (a_head->arrival_time_s > now || b_head->arrival_time_s > now) {
            if (_diagnostics_enabled) ++_diagnostics.idle_need_more_polls;
            return none;
          }
          const Candidate a = candidate(a_head, now);
          const Candidate b = candidate(b_head, now);
          const bool choose_a = a.valid && (!b.valid || a.common_completion_time >= b.common_completion_time);
          const Candidate &chosen = choose_a ? a : b;
          FusionRuntimeResult result{};
          const bool copied = chosen.valid && copy_candidate(
              chosen, std::span<uint32_t>(_staging), result,
              choose_a ? FusionRuntimeOutput::SingleA : FusionRuntimeOutput::SingleB);
          const FusionLineRecord *identity = _has_last_output
              ? (_last_output_from_b ? b_head : a_head) : (b_head ? b_head : a_head);
          FusionRuntimeResult next_row{};
          if (identity) {
            next_row.width = identity->width;
            next_row.pal = identity->pal;
            next_row.field_parity = identity->field_parity;
            next_row.field_sequence = identity->field_sequence;
            next_row.picture_row = identity->picture_row;
            next_row.input_generation = identity->input_generation;
            next_row.decoder_generation = identity->decoder_generation;
            next_row.source_time_seconds = identity->arrival_time_s;
          }
          // Consume corresponding rows even when neither decoder is display-eligible
          // (for example, while horizontal sync is still acquiring). The clock estimator
          // deliberately rejects unlocked rows; retaining them would pin both SPSC queues
          // and prevent later locked rows from reaching the estimator.
          if (_a.generation_epoch() != process_a_epoch ||
              _b.generation_epoch() != process_b_epoch ||
              !_a.pop_if_generation_epoch(process_a_epoch) ||
              !_b.pop_if_generation_epoch(process_b_epoch) ||
              _a.generation_epoch() != process_a_epoch ||
              _b.generation_epoch() != process_b_epoch) {
            if (_diagnostics_enabled) ++_diagnostics.epoch_change_drops;
            return none;
          }
          if (!copied) {
            FusionRuntimeResult held{};
            if (identity && hold_previous_row(next_row, now, output, held)) return held;
            if (identity && output.size() < static_cast<std::size_t>(next_row.width)) {
              if (_diagnostics_enabled) ++_diagnostics.output_bounds_failures;
            } else {
              if (_diagnostics_enabled) ++_diagnostics.ineligible_source_consumes;
            }
            if (_diagnostics_enabled) ++_diagnostics.lost_rows;
            if (_diagnostics_enabled) ++_diagnostics.no_output_rows;
            return none;
          }
          std::copy_n(_staging.begin(), result.width, output.begin());
          result.source_age_seconds = now - chosen.common_completion_time;
          if (choose_a) {
            if (_diagnostics_enabled) ++_diagnostics.fallback_a_rows;
            if (_diagnostics_enabled) _diagnostics.fallback_a_pixels += static_cast<uint64_t>(result.width);
          } else {
            if (_diagnostics_enabled) ++_diagnostics.fallback_b_rows;
            if (_diagnostics_enabled) _diagnostics.fallback_b_pixels += static_cast<uint64_t>(result.width);
          }
          note_output_row(result);
          record_contribution(now, choose_a ? static_cast<uint64_t>(result.width) : 0,
                              choose_a ? 0 : static_cast<uint64_t>(result.width));
          remember_output(result, std::span<const uint32_t>(output.data(), static_cast<std::size_t>(result.width)), !choose_a);
          return result;
        }
      } else {
        if (_diagnostics_enabled) ++_diagnostics.clock_rejections;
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
        a_head->width == b_head->width) {
      const bool clock_observed = _live_clock.observe(*a_head, *b_head, now);
      if (_diagnostics_enabled && clock_observed) ++_diagnostics.clock_observations;
    }
    live_calibration = _live_clock.calibration(now);
  }
  if (!live_calibration.valid && _a.front() && !_b.front()) {
    // The A decoder can finish before B's callback is consumed. Hold its bounded queue
    // briefly, then use host callback-arrival time for freshness; this does not assume
    // that the receiver-local source clocks are shared or phase coherent.
    const auto *a_head = _a.front();
    const double age = now - a_head->arrival_time_s;
    if (!std::isfinite(age) || age < _config.max_pair_wait_seconds) {
      if (_diagnostics_enabled) ++_diagnostics.idle_need_more_polls;
      return none;
    }
    auto result = fallback(now, output, true, process_a_epoch, process_b_epoch);
    if (result.output == FusionRuntimeOutput::None) if (_diagnostics_enabled) ++_diagnostics.idle_need_more_polls;
    return result;
  }
  if (!live_calibration.valid) {
    // Never compare an expired/uncalibrated A source clock with B's. Clear the old
    // transform; fallback() uses host callback arrivals until a new mapping is valid.
    _a_to_b = {};
    _pairer.set_clock_calibration({});
    if (_diagnostics_enabled) {
      _diagnostics.last_clock_offset_s = 0;
      _diagnostics.last_clock_drift_ppm = 0;
    }
    _diagnostics.last_clock_uncertainty_s = std::numeric_limits<double>::infinity();
    _diagnostics.last_clock_uncertainty_valid = false;
    auto result = fallback(now, output, true, process_a_epoch, process_b_epoch);
    if (result.output == FusionRuntimeOutput::None) if (_diagnostics_enabled) ++_diagnostics.idle_need_more_polls;
    return result;
  }
  _a_to_b = live_calibration;
  _pairer.set_clock_calibration(live_calibration);

  } else {
    _pairer.set_clock_calibration(_a_to_b);
  }

  if (_a_to_b.valid) {
    if (_diagnostics_enabled) {
      _diagnostics.last_clock_offset_s = _a_to_b.offset_s;
      _diagnostics.last_clock_drift_ppm = _a_to_b.drift_ppm;
    }
    _diagnostics.last_clock_uncertainty_s = _a_to_b.uncertainty_s;
    _diagnostics.last_clock_uncertainty_valid = std::isfinite(_a_to_b.uncertainty_s);
  }

  FusionLinePair pair{};
  const auto status = _pairer.next(now, pair);
  if (status == FusionPairStatus::Pair) {
    FusionLineProcessResult processed{};
    const bool fused = register_score_and_fuse_pair(
        pair, now, _config.quality, _config.registration, _selector, _workspace,
        std::span<uint32_t>(_staging), processed);
    record_quality(now, processed);
    _diagnostics.last_registration_valid = processed.registration_valid;
    _diagnostics.last_registration_confidence = processed.registration_confidence;
    if (_diagnostics_enabled) _diagnostics.last_registration_error = processed.registration_error;

    // If registration/quality fails, stage the freshest eligible member as the safe fallback.
    Candidate a = candidate(pair.a, now);
    Candidate b = candidate(pair.b, now);
    const bool choose_a = a.valid && (!b.valid || a.common_completion_time >= b.common_completion_time);
    const Candidate &chosen = choose_a ? a : b;
    // consume_pair() releases both borrowed queue slots to their producers. Snapshot every
    // field needed after release before the producer can overwrite the selected record.
    const int chosen_width = chosen.valid ? chosen.row->width : 0;
    if (_diagnostics_enabled) {
      _diagnostics.last_clock_offset_s = _a_to_b.offset_s;
      _diagnostics.last_clock_drift_ppm = _a_to_b.drift_ppm;
    }
    _diagnostics.last_clock_uncertainty_s = _a_to_b.uncertainty_s;
    _diagnostics.last_pair_skew_s = pair.skew_s;
    if (_diagnostics_enabled) {
      _diagnostics.maximum_absolute_pair_skew_s = std::max(
          _diagnostics.maximum_absolute_pair_skew_s, std::abs(pair.skew_s));
      _diagnostics.last_pair_age_a_s = now - pair.a->arrival_time_s;
      _diagnostics.last_pair_age_b_s = now - pair.b->arrival_time_s;
    }
    if (pair.a->holdover || pair.b->holdover) if (_diagnostics_enabled) ++_diagnostics.holdover_rejections;
    if (!fused && chosen.valid) {
      std::copy_n(chosen.row->pixels.begin(), chosen.row->width, _staging.begin());
    }

    // Queue slots become producer-owned as soon as consume_pair() returns. Stage every
    // pixel and metadata field while the borrowed row pointers are still valid, then release
    // the pair and publish only if the generation boundary remained stable.
    if (fused) {
      const int width = pair.a->width;
      if (output.size() < static_cast<std::size_t>(width) ||
          processed.overlap_x_a < 0 ||
          processed.overlap_x_a + processed.output_width > width) {
        if (!_pairer.consume_pair()) {
          if (_diagnostics_enabled) ++_diagnostics.pair_rejections;
          if (_diagnostics_enabled) ++_diagnostics.consume_pair_failures;
          return none;
        }
        if (_diagnostics_enabled) ++_diagnostics.output_bounds_failures;
        if (_diagnostics_enabled) ++_diagnostics.lost_rows;
        if (_diagnostics_enabled) ++_diagnostics.no_output_rows;
        return none;
      }
      // Preserve the full decoder width. The registered overlap replaces its aligned region;
      // the non-overlap margins remain from A rather than cropping the FrameSink geometry.
      std::copy_n(pair.a->pixels.begin(), width, output.begin());
      std::copy_n(_staging.begin(), processed.output_width,
                  output.begin() + processed.overlap_x_a);
      FusionRuntimeResult result{};
      result.output = FusionRuntimeOutput::Fused;
      result.width = width;
      result.pal = pair.b->pal;
      result.field_parity = pair.b->field_parity;
      result.field_sequence = pair.b->field_sequence;
      result.picture_row = pair.b->picture_row;
      result.input_generation = pair.b->input_generation;
      result.decoder_generation = pair.b->decoder_generation;
      result.source_time_seconds = std::max(pair.a->arrival_time_s, pair.b->arrival_time_s);
      result.fusion = processed;
      if (!_pairer.consume_pair()) {
        if (_diagnostics_enabled) ++_diagnostics.pair_rejections;
        if (_diagnostics_enabled) ++_diagnostics.consume_pair_failures;
        return none;
      }
      _fallback_source_locked = false;
      note_output_row(result);
      remember_output(result, std::span<const uint32_t>(output.data(), static_cast<std::size_t>(result.width)), true);
      if (_diagnostics_enabled) ++_diagnostics.fused_rows;
      // The unregistered margins are copied from A; the overlap is attributed using
      // the selector's actual region decisions, not a synthetic A/B split.
      const uint64_t overlap = static_cast<uint64_t>(processed.output_width);
      const uint64_t full_width = static_cast<uint64_t>(width);
      const uint64_t margins_from_a = full_width > overlap ? full_width - overlap : 0;
      if (_diagnostics_enabled) _diagnostics.fused_a_pixels += static_cast<uint64_t>(processed.selected_a_pixels) + margins_from_a;
      if (_diagnostics_enabled) _diagnostics.fused_b_pixels += static_cast<uint64_t>(processed.selected_b_pixels);
      record_contribution(now,
          static_cast<uint64_t>(processed.selected_a_pixels) + margins_from_a,
          static_cast<uint64_t>(processed.selected_b_pixels));
      return result;
    }

    if (_diagnostics_enabled) ++_diagnostics.registration_rejections;
    if (_diagnostics_enabled) ++_diagnostics.registration_fallbacks;
    if (chosen.valid && output.size() >= static_cast<std::size_t>(chosen.row->width)) {
      const int width = chosen.row->width;
      std::copy_n(_staging.begin(), width, output.begin());
      FusionRuntimeResult result{};
      result.output = choose_a ? FusionRuntimeOutput::SingleA : FusionRuntimeOutput::SingleB;
      result.width = width;
      result.source_age_seconds = now - chosen.common_completion_time;
      result.pal = chosen.row->pal;
      result.field_parity = chosen.row->field_parity;
      result.field_sequence = chosen.row->field_sequence;
      result.picture_row = chosen.row->picture_row;
      result.input_generation = chosen.row->input_generation;
      result.decoder_generation = chosen.row->decoder_generation;
      // FrameSink timestamps use the common host clock for both fused and single-source rows.
      result.source_time_seconds = chosen.row->arrival_time_s;
      if (!_pairer.consume_pair()) {
        if (_diagnostics_enabled) ++_diagnostics.pair_rejections;
        if (_diagnostics_enabled) ++_diagnostics.consume_pair_failures;
        return none;
      }
      if (choose_a) {
        if (_diagnostics_enabled) ++_diagnostics.fallback_a_rows;
        if (_diagnostics_enabled) _diagnostics.fallback_a_pixels += static_cast<uint64_t>(chosen_width);
      } else {
        if (_diagnostics_enabled) ++_diagnostics.fallback_b_rows;
        if (_diagnostics_enabled) _diagnostics.fallback_b_pixels += static_cast<uint64_t>(chosen_width);
      }
      _fallback_source_locked = false;
      note_output_row(result);
      remember_output(result, std::span<const uint32_t>(output.data(), static_cast<std::size_t>(result.width)), !choose_a);
      record_contribution(now, choose_a ? static_cast<uint64_t>(chosen_width) : 0,
                          choose_a ? 0 : static_cast<uint64_t>(chosen_width));
      return result;
    }
    FusionRuntimeResult next_row{};
    const FusionLineRecord *identity = _has_last_output && !_last_output_from_b ? pair.a : pair.b;
    if (identity) {
      next_row.width = identity->width;
      next_row.pal = identity->pal;
      next_row.field_parity = identity->field_parity;
      next_row.field_sequence = identity->field_sequence;
      next_row.picture_row = identity->picture_row;
      next_row.input_generation = identity->input_generation;
      next_row.decoder_generation = identity->decoder_generation;
      next_row.source_time_seconds = identity->arrival_time_s;
    }
    if (!_pairer.consume_pair()) {
      if (_diagnostics_enabled) ++_diagnostics.pair_rejections;
      if (_diagnostics_enabled) ++_diagnostics.consume_pair_failures;
      return none;
    }
    FusionRuntimeResult held{};
    if (!chosen.valid && hold_previous_row(next_row, now, output, held)) return held;
    if (chosen.valid || output.size() < static_cast<std::size_t>(next_row.width)) {
      if (_diagnostics_enabled) ++_diagnostics.output_bounds_failures;
    } else {
      if (_diagnostics_enabled) ++_diagnostics.ineligible_source_consumes;
    }
    if (_diagnostics_enabled) ++_diagnostics.lost_rows;
    if (_diagnostics_enabled) ++_diagnostics.no_output_rows;
    return none;
  }

  if (_diagnostics_enabled) {
    if (status == FusionPairStatus::DroppedMismatch) ++_diagnostics.mismatch_rejections;
    else if (status == FusionPairStatus::DroppedSkew) ++_diagnostics.skew_rejections;
    else if (status == FusionPairStatus::InvalidClock) ++_diagnostics.invalid_clock_rejections;
  }
  if (status != FusionPairStatus::NeedMore) if (_diagnostics_enabled) ++_diagnostics.pair_rejections;
  const auto *a_head = _a.front();
  const auto *b_head = _b.front();
  auto result = fallback(now, output, status != FusionPairStatus::NeedMore, process_a_epoch, process_b_epoch);
  if (result.output != FusionRuntimeOutput::None && status == FusionPairStatus::NeedMore)
    if (_diagnostics_enabled) ++_diagnostics.fallback_wait_expiries;
  if (result.output == FusionRuntimeOutput::None && status != FusionPairStatus::NeedMore && (a_head || b_head))
    if (_diagnostics_enabled) ++_diagnostics.fallback_without_eligible_source;
  if (result.output == FusionRuntimeOutput::None) {
    if (status == FusionPairStatus::NeedMore) {
      if (_diagnostics_enabled) ++_diagnostics.idle_need_more_polls;
    } else {
      if (_diagnostics_enabled) ++_diagnostics.lost_rows;
      if (_diagnostics_enabled) ++_diagnostics.no_output_rows;
    }
  }
  return result;
}

}  // namespace kp::fusion
