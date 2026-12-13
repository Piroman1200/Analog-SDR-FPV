#include "optical_measurement.h"

namespace kp {

OpticalMeasurement::OpticalMeasurement(Config config)
    : _roi(config.roi), _seed(config.seed), _initial_seed(config.seed) {
  _session.begin_next_run(_seed);
}

void OpticalMeasurement::next_run() {
  // The Android target mirrors OpticalTransitionSequence's xorshift32 generator. Keep the
  // seed stable so every bounded run starts with the same reproducible state sequence.
  _session.begin_next_run(_seed);
  _roi.reset();
  _seen_generation_resets = _roi.generation_resets();
}

bool OpticalMeasurement::record_presented(double presented_s, bool white) {
  const bool ok = _session.record_presented_transition(presented_s, white);
  ++(ok ? _stats.transitions_recorded : _stats.transitions_rejected);
  return ok;
}

void OpticalMeasurement::push_line(const OpticalLineSample &line) {
  if (!valid()) return;
  ++_stats.lines_in;
  OpticalRoiObservation obs;
  const bool field_done = _roi.push(line, obs);
  if (_roi.generation_resets() != _seen_generation_resets) {
    // The source or decoder restarted: the run's transitions and observations are from different
    // streams, so nothing from it may be correlated. Discard the run; never splice across a restart.
    ++_stats.invalidated_runs;
    _session.begin_next_run(_seed);
    _seen_generation_resets = _roi.generation_resets();
    return;  // the finished field belonged to the discarded stream
  }
  if (field_done) consume_observation(obs);
}

void OpticalMeasurement::consume_observation(const OpticalRoiObservation &obs) {
  if (obs.first_valid) {
    if (_session.observe_first_pixel(obs.first_time_s, obs.first_white)) ++_stats.first_observations;
    else ++_stats.rejected_observations;
  }
  if (obs.full_valid) {
    if (_session.observe_full_frame(obs.full_time_s, obs.full_white)) ++_stats.full_observations;
    else ++_stats.rejected_observations;
  }
}

bool OpticalMeasurement::finish_run() {
  // The final decoded field has no following field boundary to trigger push() completion.
  // Flush it before evaluating so its observations are not silently lost at stop/restart.
  OpticalRoiObservation final_field;
  if (_roi.flush(final_field)) consume_observation(final_field);
  const bool accepted = _session.finish_run();
  // finish_run() is followed by a reset for the next sample. Preserve this attempt's
  // correlation diagnostics separately so callers can display its confidence alongside
  // the cumulative median/MAD summary after the active correlators have been reset.
  const auto completed = _session.summary();
  _last_first = completed.first_pixel.latest;
  _last_full = completed.full_frame.latest;
  next_run();
  return accepted;
}

void OpticalMeasurement::abort_run() { next_run(); }

void OpticalMeasurement::clear() {
  _seed = _initial_seed;
  _session.clear();
  _session.begin_next_run(_seed);
  _roi.reset();
  _stats = {};
  _last_first = {};
  _last_full = {};
  _seen_generation_resets = _roi.generation_resets();
}

OpticalSessionSummary OpticalMeasurement::summary() const {
  auto out = _session.summary();
  out.first_pixel.latest = _last_first;
  out.full_frame.latest = _last_full;
  return out;
}

}  // namespace kp
