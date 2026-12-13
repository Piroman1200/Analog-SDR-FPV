// Bounded optical loopback measurement pipeline: decoded-line telemetry + presented-frame commits -> latency.
// Original implementation for SDR FPV; no upstream code reused. Header-only so the same code is built into the
// JNI library and the host tests. Fixed storage after construction; every method is called from ONE thread
// (the JNI polling thread), so there is no locking here.
//
//   Calibrating : the target toggles; OpticalRoiCalibrator finds the picture-row x luma-bin region that follows it.
//   Verifying   : OpticalRoiCoverage measures how many ROI rows a real decoder field delivers -> observer min_rows.
//   Measuring   : OpticalRoiObserver -> OpticalLatencySession, repeated fixed-size runs.
//   Done        : target run count reached.   Failed: a stated reason; nothing is invented.
//
// A source/decoder generation change discards the run in progress and restarts calibration (the picture's row
// mapping may have changed); runs already completed are kept. Presentation times are Android HWUI frame-commit
// times, a proxy for scanout; the summary says so and never reports them as panel scanout.
#pragma once
#include <cstdint>
#include <optional>

#include "optical_line_capture.h"
#include "optical_roi_calibrator.h"
#include "optical_roi_observer.h"
#include "optical_session.h"

namespace kp {

class OpticalMeasurement {
 public:
  enum class State : uint8_t { Calibrating, Verifying, Measuring, Done, Failed };
  enum class Failure : uint8_t { None, NoRoi, LowCoverage, SessionInvalid };
  struct Config {
    uint32_t calibration_fields = 100;       // minimum fields before an ROI is chosen (~2 s of PAL/NTSC)
    uint32_t calibration_commits = 6;        // minimum presented target transitions seen before choosing
    uint32_t max_calibration_fields = 1500;  // after the first target transition; then Failed(NoRoi)
    uint32_t verify_fields = 40;
    int min_rows_floor = 4;                  // fewer measured ROI rows per field than this -> Failed(LowCoverage)
    uint32_t run_observations = 400;         // field observations per run (correlator holds 512)
    double run_max_s = 12.0;                 // or this much observation time, whichever first
    uint32_t target_runs = 20;               // bench requirement: >= 20 runs per receiver
    uint32_t max_runs = 40;
    uint32_t seed = 0x6d2b79f5u;
    OpticalRoiCalibrator::Config calibrator{};
  };
  struct Stats {
    uint64_t lines = 0, sync_lines = 0, pixel_lines = 0, timestamped_lines = 0;  // since the last generation change
    uint64_t commits = 0, rejected_commits = 0;
    uint64_t first_observations = 0, full_observations = 0, fields_observed = 0;
    uint32_t discarded_runs = 0, generation_restarts = 0, attempted_runs = 0;
  };
  struct Snapshot {
    State state = State::Calibrating;
    Failure failure = Failure::None;
    OpticalRoi roi{};
    int min_rows = 0, median_rows = 0;
    Stats stats{};
    OpticalSessionSummary session{};
    uint64_t roi_rejected_lines = 0;
  };

  OpticalMeasurement() : OpticalMeasurement(Config{}) {}
  explicit OpticalMeasurement(Config config)
      : _cfg(config), _calibrator(config.calibrator),
        _session(OpticalTransitionSequence::Config{}, OpticalSequenceCorrelator::Config{}) {
    _session.clear();
    _seed = _cfg.seed;
    if (!_session.valid()) { _state = State::Failed; _failure = Failure::SessionInvalid; }
  }

  void reset() {
    _calibrator.reset();
    _observer.reset();
    _stats = Stats{};
    _state = State::Calibrating;
    _failure = Failure::None;
    _roi = OpticalRoi{};
    _min_rows = _median_rows = 0;
    _fields_in_calibration = _fields_since_first_commit = 0;
    _have_gen = _have_field = false;
    _have_commit = false;
    _calib_commits = 0;
    _seed = _cfg.seed;
    _session.clear();
    _run_obs = 0;
    _run_first_s = 0;
    if (!_session.valid()) { _state = State::Failed; _failure = Failure::SessionInvalid; }
  }

  // Presented target transition (HWUI frame-commit proxy). commit_time_ns is System.nanoTime(), which shares
  // CLOCK_MONOTONIC with the decoder's steady-clock timestamps.
  void push_commit(bool white, int64_t commit_time_ns) {
    if (commit_time_ns <= 0) { ++_stats.rejected_commits; return; }
    const double t = static_cast<double>(commit_time_ns) * 1e-9;
    if (_have_commit && (t <= _last_commit_s || white == _last_commit_white)) {
      ++_stats.rejected_commits;  // non-monotonic or same-state: not a display transition
      return;
    }
    _have_commit = true;
    _last_commit_s = t;
    _last_commit_white = white;
    ++_stats.commits;
    if (_state == State::Calibrating || _state == State::Verifying) ++_calib_commits;
    if (_state == State::Measuring && !_session.record_presented_transition(t, white)) ++_stats.rejected_commits;
  }

  void push_line(const OpticalLineSample &line) {
    if (_state == State::Done || _state == State::Failed) return;
    if (_have_gen && (line.input_stream_generation != _stream || line.decoder_instance_generation != _decoder)) {
      restart_after_generation_change();
    }
    if (!_have_gen) {
      _have_gen = true;
      _stream = line.input_stream_generation;
      _decoder = line.decoder_instance_generation;
      _stats.lines = _stats.sync_lines = _stats.pixel_lines = _stats.timestamped_lines = 0;
    }
    ++_stats.lines;
    if ((line.flags & 0x04) != 0 && (line.flags & 0x08) == 0) ++_stats.sync_lines;
    if ((line.flags & 0x10) != 0) ++_stats.pixel_lines;
    if ((line.flags & 0x60) == 0x60) ++_stats.timestamped_lines;

    if (!_have_field || line.field_sequence != _field) {
      if (_have_field) on_field_end();
      _have_field = true;
      _field = line.field_sequence;
      if (_state == State::Done || _state == State::Failed) return;
    }
    switch (_state) {
      case State::Calibrating: _calibrator.push(line); break;
      case State::Verifying: _coverage.push(line); break;
      case State::Measuring: measure(line); break;
      default: break;
    }
  }

  Snapshot snapshot() const {
    Snapshot s;
    s.state = _state;
    s.failure = _failure;
    s.roi = _roi;
    s.min_rows = _min_rows;
    s.median_rows = _median_rows;
    s.stats = _stats;
    s.session = _session.summary();
    if (_observer) s.roi_rejected_lines = _observer->rejected_lines();
    return s;
  }
  State state() const { return _state; }

 private:
  Config _cfg;
  OpticalRoiCalibrator _calibrator;
  OpticalRoiCoverage _coverage;
  std::optional<OpticalRoiObserver> _observer;
  OpticalLatencySession _session;
  Stats _stats{};
  State _state = State::Calibrating;
  Failure _failure = Failure::None;
  OpticalRoi _roi{};
  int _min_rows = 0, _median_rows = 0;
  bool _have_gen = false, _have_field = false;
  uint64_t _stream = 0, _decoder = 0, _field = 0;
  uint32_t _fields_in_calibration = 0, _fields_since_first_commit = 0, _calib_commits = 0;
  bool _have_commit = false, _last_commit_white = false;
  double _last_commit_s = 0;
  uint32_t _seed = 0;
  uint32_t _run_obs = 0;
  double _run_first_s = 0;

  void restart_after_generation_change() {
    ++_stats.generation_restarts;
    if (_state == State::Measuring && _run_obs > 0) ++_stats.discarded_runs;  // never finish a run across a source change
    if (_state == State::Measuring) {
      _session.begin_next_run(++_seed);  // drop the interrupted run's correlator state; completed samples stay
      _run_obs = 0;
    }
    _observer.reset();
    _calibrator.reset();
    _roi = OpticalRoi{};
    _min_rows = _median_rows = 0;
    _fields_in_calibration = _fields_since_first_commit = 0;
    _calib_commits = 0;
    _have_gen = false;
    _have_field = false;
    _state = State::Calibrating;
  }

  void on_field_end() {
    if (_state == State::Calibrating) {
      ++_fields_in_calibration;
      if (_calib_commits > 0) ++_fields_since_first_commit;
      if (_fields_in_calibration >= _cfg.calibration_fields && _calib_commits >= _cfg.calibration_commits) {
        const OpticalRoi roi = _calibrator.select();
        if (roi.valid) {
          _roi = roi;
          _coverage.begin(roi, _cfg.calibrator.flags_required);
          _state = State::Verifying;
        } else if (_fields_since_first_commit >= _cfg.max_calibration_fields) {
          fail(Failure::NoRoi);
        }
      } else if (_fields_since_first_commit >= _cfg.max_calibration_fields) {
        fail(Failure::NoRoi);
      }
    } else if (_state == State::Verifying) {
      if (_coverage.fields() >= static_cast<int>(_cfg.verify_fields)) begin_measuring();
    }
  }

  void begin_measuring() {
    _min_rows = _coverage.min_rows();
    _median_rows = _coverage.median_rows();
    if (_min_rows < _cfg.min_rows_floor) { fail(Failure::LowCoverage); return; }
    OpticalRoiObserver::Config oc;
    oc.row_begin = _roi.row_begin; oc.row_end = _roi.row_end;
    oc.bin_begin = _roi.bin_begin; oc.bin_end = _roi.bin_end;
    oc.min_rows = _min_rows;
    oc.black_max = _cfg.calibrator.black_max; oc.white_min = _cfg.calibrator.white_min;
    oc.flags_required = _cfg.calibrator.flags_required;
    _observer.emplace(oc);
    if (!_observer->valid_config()) { fail(Failure::NoRoi); return; }
    start_run();
    _state = State::Measuring;
  }

  void start_run() {
    _session.begin_next_run(_seed++);
    ++_stats.attempted_runs;
    _run_obs = 0;
    _run_first_s = 0;
    // The state at the start of a run is the last presented transition; give the correlator that anchor.
    if (_have_commit) _session.record_presented_transition(_last_commit_s, _last_commit_white);
  }

  void measure(const OpticalLineSample &line) {
    OpticalRoiObservation obs;
    if (!_observer->push(line, obs)) return;
    ++_stats.fields_observed;
    if (obs.first_valid && _session.observe_first_pixel(obs.first_time_s, obs.first_white)) ++_stats.first_observations;
    if (obs.full_valid && _session.observe_full_frame(obs.full_time_s, obs.full_white)) ++_stats.full_observations;
    if (!obs.first_valid && !obs.full_valid) return;
    const double t = obs.full_valid ? obs.full_time_s : obs.first_time_s;
    if (_run_obs == 0) _run_first_s = t;
    ++_run_obs;
    if (_run_obs >= _cfg.run_observations || t - _run_first_s >= _cfg.run_max_s) end_run();
  }

  void end_run() {
    _session.finish_run();
    const OpticalSessionSummary s = _session.summary();
    if (s.completed_runs >= _cfg.target_runs || _stats.attempted_runs >= _cfg.max_runs) {
      _state = State::Done;
      return;
    }
    start_run();
  }

  void fail(Failure f) {
    _failure = f;
    _state = State::Failed;
  }
};

}  // namespace kp
