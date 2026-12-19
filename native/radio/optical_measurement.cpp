#include "optical_measurement.h"

#include <algorithm>
#include <cmath>

namespace kp {
namespace {
constexpr uint8_t kRequired = 2 | 4 | 16 | 128;  // identity, sync, pixels and receiver-output timestamp
constexpr uint8_t kHoldover = 8;
constexpr double kMinDelay = 0.020, kMaxDelay = 1.000, kStep = 0.004, kExclude = 0.060;
constexpr double kDrift = 1.0;       // half-width of the moving mean that removes exposure drift
constexpr double kMinScore = 0.5, kMinMargin = 0.05;  // match quality, not brightness
constexpr int kMinTransitions = 16, kTop = 8;

double median(std::vector<double> &v) {
  std::nth_element(v.begin(), v.begin() + static_cast<long>(v.size() / 2), v.end());
  return v[v.size() / 2];
}

double median_copy(std::vector<double> v) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  const size_t n = v.size();
  return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) * 0.5;
}

double mad(const std::vector<double> &values, double center) {
  std::vector<double> deviations;
  deviations.reserve(values.size());
  for (double value : values) deviations.push_back(std::abs(value - center));
  return median_copy(deviations);
}

// Subtract a centred moving mean (in time) from x.
void detrend(const std::vector<double> &t, std::vector<double> &x, std::vector<double> &sum) {
  const size_t n = x.size();
  sum.assign(n + 1, 0);
  for (size_t i = 0; i < n; ++i) sum[i + 1] = sum[i] + x[i];
  for (size_t i = 0, lo = 0, hi = 0; i < n; ++i) {
    while (t[lo] < t[i] - kDrift) ++lo;
    while (hi < n && t[hi] <= t[i] + kDrift) ++hi;
    x[i] -= (sum[hi] - sum[lo]) / static_cast<double>(hi - lo);
  }
}
}  // namespace

OpticalMeasurement::OpticalMeasurement()
    : _luma(static_cast<size_t>(kMaxFields) * kRows * kBins),
      _start(static_cast<size_t>(kMaxFields) * kRows), _end(_start.size()) {
  _fields.reserve(kMaxFields);
  _transitions.reserve(kMaxTransitions);
}

void OpticalMeasurement::next_run() {
  _fields.clear();
  _transitions.clear();
  std::fill(_start.begin(), _start.end(), 0.0);
  _source_set = false;
  _poisoned = false;
}

bool OpticalMeasurement::record_presented(double presented_s, bool white, bool present_fence) {
  if (_poisoned) {
    ++_stats.transitions_rejected;
    ++_stats.rejected_poisoned_transition;
    return false;
  }
  if (_transitions.empty()) _fence = present_fence;
  if (present_fence != _fence) {
    _poisoned = true;
    ++_stats.transitions_rejected;
    ++_stats.rejected_timestamp_source;
    return false;
  }
  if (!std::isfinite(presented_s) || presented_s <= 0) {
    ++_stats.transitions_rejected;
    ++_stats.rejected_invalid_transition_time;
    return false;
  }
  if (_transitions.size() == kMaxTransitions) {
    ++_stats.transitions_rejected;
    ++_stats.rejected_capacity;
    return false;
  }
  if (!_transitions.empty() &&
      (presented_s <= _transitions.back().t || white == _transitions.back().white)) {
    ++_stats.transitions_rejected;
    ++_stats.rejected_transition_order;
    return false;
  }
  _transitions.push_back({presented_s, white});
  ++_stats.transitions_recorded;
  return true;
}

void OpticalMeasurement::push_line(const OpticalLineSample &line) {
  ++_stats.lines_in;
  if (_poisoned) {
    ++_stats.rejected_observations;
    ++_stats.rejected_poisoned;
    return;
  }
  const bool source_time_valid = (line.flags & 32u) != 0;
  const bool completion_time_valid = (line.flags & 64u) != 0;
  auto reject_metadata = [&](uint64_t &reason) {
    ++_stats.rejected_observations;
    ++_stats.rejected_invalid_metadata;
    ++reason;
  };
  if ((line.flags & kRequired) != kRequired) {
    reject_metadata(_stats.rejected_missing_flags);
    return;
  }
  if (line.flags & kHoldover) {
    reject_metadata(_stats.rejected_holdover);
    return;
  }
  if (line.picture_row < 0 || line.picture_row >= kRows) {
    reject_metadata(_stats.rejected_invalid_row);
    return;
  }
  if (line.field_parity != 0 && line.field_parity != 1) {
    reject_metadata(_stats.rejected_invalid_parity);
    return;
  }
  if (!std::isfinite(line.receiver_output_time_s) || line.receiver_output_time_s <= 0) {
    reject_metadata(_stats.rejected_invalid_receiver_timestamp);
    return;
  }
  if (source_time_valid && (!std::isfinite(line.source_line_time_s) || line.source_line_time_s <= 0)) {
    reject_metadata(_stats.rejected_invalid_source_timestamp);
    return;
  }
  if (completion_time_valid && (!std::isfinite(line.row_completion_time_s) ||
                                line.row_completion_time_s <= 0 ||
                                (source_time_valid && line.row_completion_time_s < line.source_line_time_s))) {
    reject_metadata(_stats.rejected_invalid_completion_timestamp);
    return;
  }
  if (_source_set && (line.input_stream_generation != _stream ||
                      line.decoder_instance_generation != _decoder)) {
    if (!_poisoned) ++_stats.invalidated_runs;
    _poisoned = true;
    ++_stats.rejected_observations;
    ++_stats.rejected_source_generation;
    return;
  }
  _source_set = true;
  _stream = line.input_stream_generation;
  _decoder = line.decoder_instance_generation;
  if (!_fields.empty()) {
    const Field &last = _fields.back();
    if (line.field_sequence < last.sequence ||
        (line.field_sequence == last.sequence && line.field_parity != last.parity)) {
      ++_stats.rejected_observations;
      ++_stats.rejected_field_order;
      return;
    }
  }
  if (_fields.empty() || _fields.back().sequence != line.field_sequence) {
    if (_fields.size() == kMaxFields) {
      ++_stats.rejected_observations;
      ++_stats.rejected_capacity;
      return;
    }
    _fields.push_back({line.field_sequence, line.field_parity});
  }
  const size_t c = cell(static_cast<int>(_fields.size()) - 1, line.picture_row);
  if (_start[c] > 0) {
    ++_stats.rejected_observations;
    ++_stats.rejected_duplicate_row;
    return;
  }
  // Correlate at the final selected-mode FrameSink boundary, not at the earlier RF sample
  // timestamp. Keep source_line_time_s separately in the capture record for clock diagnostics.
  _start[c] = line.receiver_output_time_s;
  _end[c] = line.receiver_output_time_s;
  std::copy(line.luma.begin(), line.luma.end(), _luma.begin() + static_cast<long>(c * kBins));
}

void OpticalMeasurement::analyze(OpticalCorrelationResult &first, OpticalCorrelationResult &full) {
  const int fields = static_cast<int>(_fields.size());
  if (static_cast<int>(_transitions.size()) <= kMinTransitions || fields < 64) return;

  // 1. Block means (kBlockRows rows x 1 bin) per field, on the samples the pattern covers for every delay.
  constexpr int kBlocks = kRows / kBlockRows, kCells = kBlocks * kBins;
  struct Series { std::vector<double> t, x; double power = 0; int block = 0, bin = 0; };
  std::vector<Series> series;
  std::vector<double> sum;
  const double from = _transitions.front().t + kMaxDelay, to = _transitions.back().t + kMinDelay;
  for (int c = 0; c < kCells; ++c) {
    Series s;
    s.block = c / kBins;
    s.bin = c % kBins;
    for (int f = 0; f < fields; ++f) {
      double v = 0, t = 0;
      int n = 0;
      for (int r = s.block * kBlockRows; r < (s.block + 1) * kBlockRows; ++r) {
        const size_t k = cell(f, r);
        if (_start[k] <= 0) continue;
        v += _luma[k * kBins + static_cast<size_t>(s.bin)];
        t += _start[k];
        ++n;
      }
      if (n < kBlockRows / 2 || t / n < from || t / n > to) continue;
      if (!s.t.empty() && t / n <= s.t.back()) continue;
      s.t.push_back(t / n);
      s.x.push_back(v / n);
    }
    if (s.t.size() < 64) continue;
    detrend(s.t, s.x, sum);
    for (double v : s.x) s.power += v * v;
    if (s.power > 1e-9) series.push_back(std::move(s));
  }
  if (series.empty()) return;

  // 2. Correlate every block with the pattern at every delay. Brightness offset and scale cancel out.
  const int delays = static_cast<int>((kMaxDelay - kMinDelay) / kStep) + 1;
  std::vector<double> score(static_cast<size_t>(delays), 0), corr(series.size()), best_corr, p;
  int best = 0;
  for (int d = 0; d < delays; ++d) {
    const double delay = kMinDelay + d * kStep;
    for (size_t i = 0; i < series.size(); ++i) {
      const Series &s = series[i];
      p.resize(s.t.size());
      for (size_t k = 0, e = 0; k < s.t.size(); ++k) {
        while (e + 1 < _transitions.size() && _transitions[e + 1].t <= s.t[k] - delay) ++e;
        p[k] = _transitions[e].white ? 1.0 : -1.0;
      }
      detrend(s.t, p, sum);
      double xp = 0, pp = 0;
      for (size_t k = 0; k < p.size(); ++k) { xp += s.x[k] * p[k]; pp += p[k] * p[k]; }
      corr[i] = pp > 1e-9 ? xp / std::sqrt(pp * s.power) : 0;
    }
    std::vector<double> top = corr;
    const size_t n = std::min<size_t>(kTop, top.size());
    std::partial_sort(top.begin(), top.begin() + static_cast<long>(n), top.end(), std::greater<>());
    for (size_t i = 0; i < n; ++i) score[static_cast<size_t>(d)] += top[i] / static_cast<double>(n);
    if (d == 0 || score[static_cast<size_t>(d)] > score[static_cast<size_t>(best)]) {
      best = d;
      best_corr = corr;
    }
  }
  double second = 0;
  for (int d = 0; d < delays; ++d)
    if (std::abs(d - best) * kStep > kExclude) second = std::max(second, score[static_cast<size_t>(d)]);
  const double peak = score[static_cast<size_t>(best)], margin = peak - second;
  first.agreement = full.agreement = peak;
  first.peak_margin = full.peak_margin = margin;
  first.ambiguous = full.ambiguous = peak >= kMinScore && margin < kMinMargin;
  if (peak < kMinScore || margin < kMinMargin) return;
  const double delay = kMinDelay + best * kStep;

  // 3. Keep the blocks that follow the pattern; average their bins into one signal per row.
  const double limit = std::max(0.4, 0.6 * *std::max_element(best_corr.begin(), best_corr.end()));
  std::vector<std::vector<int>> bins(kBlocks);
  for (size_t i = 0; i < series.size(); ++i)
    if (best_corr[i] >= limit) bins[static_cast<size_t>(series[i].block)].push_back(series[i].bin);
  std::vector<float> value(static_cast<size_t>(fields) * kRows, 0.f);
  std::vector<int> rows;
  for (int r = 0; r < kRows; ++r) {
    const auto &use = bins[static_cast<size_t>(r / kBlockRows)];
    if (use.empty()) continue;
    int present = 0;
    for (int f = 0; f < fields; ++f) {
      const size_t k = cell(f, r);
      if (_start[k] <= 0) continue;
      for (int b : use) value[k] += _luma[k * kBins + static_cast<size_t>(b)];
      value[k] /= static_cast<float>(use.size());
      ++present;
    }
    if (present > fields / 2) rows.push_back(r);
  }
  if (rows.size() < 8) return;

  // 4. Time each transition: a row has changed when it passes halfway between its levels before and after.
  std::vector<double> firsts, fulls, paired_averages;
  std::vector<double> departures, settled, baseline_mads, plateau_mads, contrasts;
  bool multiple_crossings = false;
  for (size_t i = 1; i < _transitions.size(); ++i) {
    const double T = _transitions[i].t, at = T + delay, sign = _transitions[i].white ? 1 : -1;
    int lo = 0;
    while (lo < fields - 1 && _start[cell(lo, rows.back())] < at - 0.15) ++lo;
    std::vector<double> onsets;
    std::vector<double> transition_departures, transition_settled;
    std::vector<double> transition_baseline_mads, transition_plateau_mads, transition_contrasts;
    std::vector<double> completed;  // per row: when its opposite-parity line has also arrived
    int usable = 0, rows_with_recrossing = 0;
    for (int r : rows) {
      std::vector<double> before_values, after_values;
      for (int f = lo; f < fields; ++f) {
        const size_t k = cell(f, r);
        if (_start[k] <= 0) continue;
        const double dt = _start[k] - at;
        if (dt > 0.12) break;
        if (dt >= -0.06 && dt < -0.02) before_values.push_back(value[k]);
        if (dt >= 0.08) after_values.push_back(value[k]);
      }
      if (before_values.size() < 2 || after_values.size() < 2) continue;
      const double before = median_copy(before_values);
      const double after = median_copy(after_values);
      const double amplitude = (after - before) * sign;
      if (amplitude < 2.0) continue;  // below the 8-bit noise floor: says nothing
      const double baseline_noise = mad(before_values, before);
      const double plateau_noise = mad(after_values, after);
      const double departure_threshold = std::max(3.0 * baseline_noise, amplitude * 0.10);
      const double settled_threshold = amplitude * 0.90;
      ++usable;
      bool found_departure = false, found_settled = false, found_midpoint = false, belowAgain = false;
      int midpoint_crossings = 0;
      for (int f = lo; f < fields; ++f) {
        const size_t k = cell(f, r);
        if (_start[k] <= 0 || _start[k] < at - 0.025) continue;
        if (_start[k] > at + 0.12) break;
        const double progress = (value[k] - before) * sign;
        if (!found_departure && progress >= departure_threshold) {
          transition_departures.push_back((_start[k] - T) * 1000.0);
          found_departure = true;
        }
        if (!found_settled && progress >= settled_threshold) {
          transition_settled.push_back((_start[k] - T) * 1000.0);
          found_settled = true;
        }
        if (progress < amplitude * 0.40) belowAgain = true;
        if (belowAgain && progress >= amplitude * 0.50) {
          ++midpoint_crossings;
          belowAgain = false;
        }
        if (!found_midpoint && progress >= amplitude * 0.50) {
          onsets.push_back(_start[k]);
          found_midpoint = true;
          // A row is complete once the adjacent field of the other parity has delivered it too.
          if (f + 1 < fields) {
            const Field &now = _fields[static_cast<size_t>(f)], &next = _fields[static_cast<size_t>(f + 1)];
            const size_t n = cell(f + 1, r);
            // The adjacent opposite-parity row must itself show the post-transition state.
            // A timestamped row that still contains the old field is not evidence that the
            // full interlaced frame has been refreshed.
            if (next.sequence == now.sequence + 1 && next.parity != now.parity && _start[n] > 0 &&
                _start[n] >= at - 0.025 && _start[n] <= at + 0.10 &&
                (value[n] - (before + after) / 2) * sign > 0 &&
                std::isfinite(_end[n]) && _end[n] >= _start[n])
              completed.push_back(_end[n]);
          }
        }
      }
      if (midpoint_crossings > 1) ++rows_with_recrossing;
      if (found_departure && found_settled) {
        transition_baseline_mads.push_back(baseline_noise);
        transition_plateau_mads.push_back(plateau_noise);
        transition_contrasts.push_back(amplitude);
      }
    }
    const size_t need = (rows.size() * 9 + 9) / 10;
    if (usable < static_cast<int>(rows.size() / 2) || onsets.size() < 2) continue;
    if (rows_with_recrossing > std::max(1, usable / 10)) multiple_crossings = true;
    // Use a robust earliest-row statistic for departure and a 90th-percentile row
    // statistic for settling. Pooling every row across every transition would hide
    // transition-to-transition variation and would not represent a first response.
    if (transition_departures.size() >= 2 && transition_settled.size() >= 2) {
      std::sort(transition_departures.begin(), transition_departures.end());
      std::sort(transition_settled.begin(), transition_settled.end());
      departures.push_back(transition_departures[1]);
      const size_t settled_index = std::min(transition_settled.size() - 1,
          (transition_settled.size() * 9 + 9) / 10 - 1);
      settled.push_back(transition_settled[settled_index]);
      baseline_mads.push_back(median_copy(transition_baseline_mads));
      plateau_mads.push_back(median_copy(transition_plateau_mads));
      contrasts.push_back(median_copy(transition_contrasts));
    }
    std::sort(onsets.begin(), onsets.end());
    const double first_ms = (onsets[1] - T) * 1000;
    firsts.push_back(first_ms);  // second earliest: one noisy row cannot set it
    // Do not call a partial frame complete: 90% of the rows need both parities.
    if (completed.size() < need) continue;
    std::sort(completed.begin(), completed.end());
    const double done = completed[need - 1];
    if (done > T) {
      const double full_ms = (done - T) * 1000;
      fulls.push_back(full_ms);
      // Pair only values derived from this same target transition. Never average
      // independent first/full medians, which may represent different subsets.
      paired_averages.push_back((first_ms + full_ms) * 0.5);
    }
  }
  const auto finish = [](std::vector<double> &v, OpticalCorrelationResult &out) {
    out.samples = v.size();
    if (v.size() < kMinTransitions) return;
    out.delay_ms = median(v);
    out.valid = true;
  };
  finish(firsts, first);
  finish(fulls, full);
  OpticalCorrelationResult average;
  finish(paired_averages, average);
  const auto summarize_quality = [&](OpticalCorrelationResult &out) {
    out.agreement = first.agreement;
    out.peak_margin = first.peak_margin;
    out.ambiguous = first.ambiguous;
    out.departure_ms = median_copy(departures);
    out.settled_ms = median_copy(settled);
    out.baseline_mad = median_copy(baseline_mads);
    out.plateau_mad = median_copy(plateau_mads);
    out.contrast = median_copy(contrasts);
    out.low_snr = out.contrast > 0 && out.contrast < 6.0 * std::max(out.baseline_mad, out.plateau_mad);
    out.unstable_plateau = out.contrast > 0 && out.plateau_mad > out.contrast * 0.20;
    out.multiple_crossings = multiple_crossings;
    out.slow_ramp = out.settled_ms > out.departure_ms && (out.settled_ms - out.departure_ms) > 20.0;
  };
  summarize_quality(first);
  summarize_quality(full);
  summarize_quality(average);
  // Preserve the average in the full result contract through analyze's caller.
  _last_average = average;
}

bool OpticalMeasurement::finish_run() {
  OpticalCorrelationResult first, full;
  _last_average = {};
  if (!_poisoned) analyze(first, full);
  _last_first = first;
  _last_full = full;
  // analyze() writes the paired average alongside the first/full latest values.
  _stats.first_observations += first.samples;
  _stats.full_observations += full.samples;
  bool accepted = false;
  if (first.valid && _first_samples.add(first.delay_ms)) accepted = true;
  if (full.valid && _full_samples.add(full.delay_ms)) accepted = true;
  if (_last_average.valid && _average_samples.add(_last_average.delay_ms)) accepted = true;
  if (accepted) ++_completed_runs;
  next_run();
  return accepted;
}

void OpticalMeasurement::abort_run() { next_run(); }

void OpticalMeasurement::clear() {
  next_run();
  _first_samples.clear();
  _full_samples.clear();
  _average_samples.clear();
  _last_first = {};
  _last_full = {};
  _last_average = {};
  _stats = {};
  _completed_runs = 0;
}

OpticalSessionSummary OpticalMeasurement::summary() const {
  OpticalSessionSummary out;
  out.first_pixel = {_last_first, _first_samples.summary()};
  out.full_frame = {_last_full, _full_samples.summary()};
  out.paired_average = {_last_average, _average_samples.summary()};
  out.completed_runs = _completed_runs;
  return out;
}

}  // namespace kp
