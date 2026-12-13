#include "optical_measurement.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

namespace {
using namespace kp;
bool check(bool ok, const char *what) {
  if (!ok) std::cerr << "FAIL: " << what << '\n';
  return ok;
}
constexpr uint8_t kGood = 2 | 4 | 16 | 32 | 64;

// Synthetic PAL camera-at-screen model. Frame rows 0..287, two interlaced fields (row = 2*i + parity), 144 lines per
// field, 50 fields/s. The target region follows the presented state delayed by `latency_s`; the rest of the picture
// is static mid-grey, and a "video inset" distractor region is mid-grey too.
struct Sim {
  struct Transition { double t; bool white; };
  double latency_s = 0.140;
  int roi_r0 = 60, roi_r1 = 220, roi_b0 = 6, roi_b1 = 26;
  bool target_follows_state = true;  // false: a static picture (no target at all)
  uint64_t stream = 1, decoder = 1;
  uint64_t field = 0;
  double t = 10.0;  // steady-clock seconds
  std::vector<Transition> transitions;
  size_t commit_cursor = 0;
  uint32_t rng = 12345;
  double next_transition_s = 10.35;
  bool white = false;

  uint32_t next() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
  bool presented_at(double ts) const {
    bool w = false;
    for (const auto &tr : transitions) if (tr.t <= ts) w = tr.white; else break;
    return w;
  }
  // Generate one field; deliver commits and lines through the callbacks of `m`.
  void run_field(OpticalMeasurement &m) {
    // Presented-state transitions whose commit time falls before this field start are announced first.
    while (next_transition_s < t + 0.02) {
      white = !white;
      transitions.push_back({next_transition_s, white});
      m.push_commit(white, static_cast<int64_t>(next_transition_s * 1e9));
      next_transition_s += 0.300 + 0.150 * ((next() & 0xFF) / 255.0);
    }
    const int parity = static_cast<int>(field & 1);
    for (int i = 0; i < 144; ++i) {
      const int row = 2 * i + parity;
      OpticalLineSample s;
      s.input_stream_generation = stream; s.decoder_instance_generation = decoder;
      s.field_sequence = field; s.picture_row = row; s.field_parity = static_cast<int8_t>(parity);
      s.decoder_line_index = field * 144 + i; s.flags = kGood;
      s.source_line_time_s = t + i * (0.02 / 144.0);
      s.row_completion_time_s = s.source_line_time_s + 30e-6;
      const bool in_roi = row >= roi_r0 && row < roi_r1;
      const bool state = target_follows_state ? presented_at(s.source_line_time_s - latency_s) : false;
      for (size_t b = 0; b < OpticalLineSample::kLumaBins; ++b) {
        int v = 128;  // static mid-grey picture / video-inset distractor
        if (target_follows_state && in_roi && b >= static_cast<size_t>(roi_b0) && b < static_cast<size_t>(roi_b1))
          v = (state ? 235 : 16) + static_cast<int>(next() % 13) - 6;
        if (!target_follows_state && in_roi) v = 235;  // static white: never both extremes
        s.luma[b] = static_cast<uint8_t>(std::clamp(v, 0, 255));
      }
      m.push_line(s);
    }
    ++field;
    t += 0.02;
  }
};

OpticalMeasurement::Config small_cfg() {
  OpticalMeasurement::Config c;
  c.target_runs = 5;
  c.max_runs = 12;
  return c;
}

bool calibrator_finds_rectangle_and_rejects_static_and_mid() {
  OpticalRoiCalibrator cal;
  Sim sim;
  OpticalMeasurement dummy;  // reuse the generator; lines are mirrored into the calibrator below
  for (int f = 0; f < 120; ++f) {
    const bool white = (f / 8) & 1;
    for (int i = 0; i < 144; ++i) {
      OpticalLineSample s; s.flags = kGood; s.picture_row = 2 * i + (f & 1);
      for (size_t b = 0; b < OpticalLineSample::kLumaBins; ++b) {
        const bool in = s.picture_row >= 60 && s.picture_row < 220 && b >= 6 && b < 26;
        s.luma[b] = in ? (white ? 235 : 16) : (b >= 28 && s.picture_row < 40 ? (white ? 235 : 16) : 128);
      }
      cal.push(s);
    }
  }
  const OpticalRoi roi = cal.select();
  bool ok = check(roi.valid, "ROI found");
  ok &= check(roi.row_begin >= 60 && roi.row_end <= 220, "ROI rows inside the true region");
  ok &= check(roi.bin_begin >= 6 && roi.bin_end <= 26, "ROI bins inside the true region");
  ok &= check(roi.rows() >= 150 && roi.bins() >= 16, "ROI covers most of the true region (margins only)");
  // the small bins 28.. x rows <40 patch is an active rectangle too but far smaller than the main region
  ok &= check(!(roi.bin_begin >= 28), "largest rectangle wins over a small active patch");
  OpticalRoiCalibrator empty;
  ok &= check(!empty.select().valid, "no data -> no ROI");
  return ok;
}

bool full_pipeline_recovers_injected_latency() {
  Sim sim;
  OpticalMeasurement m(small_cfg());
  int guard = 0;
  while (m.state() != OpticalMeasurement::State::Done && m.state() != OpticalMeasurement::State::Failed && guard++ < 20000)
    sim.run_field(m);
  const auto s = m.snapshot();
  bool ok = check(s.state == OpticalMeasurement::State::Done, "reaches Done");
  ok &= check(s.roi.valid && s.roi.row_begin >= 60 && s.roi.row_end <= 220 && s.roi.bin_begin >= 6 && s.roi.bin_end <= 26,
              "ROI inside the true target region");
  ok &= check(s.min_rows >= 40 && s.min_rows <= 80, "min_rows measured from the interlaced field (~half the ROI rows)");
  ok &= check(s.session.completed_runs >= 5, "completed runs");
  const auto &fp = s.session.first_pixel.samples, &ff = s.session.full_frame.samples;
  ok &= check(fp.valid && fp.count >= 5, "first-pixel samples");
  ok &= check(fp.valid && std::abs(fp.median_ms - 140.0) < 30.0, "first-pixel median recovers the injected 140 ms");
  ok &= check(ff.valid && ff.median_ms > 140.0 - 10.0 && ff.median_ms < 140.0 + 50.0, "full-ROI median >= first-pixel");
  std::cerr << "info: roi rows [" << s.roi.row_begin << "," << s.roi.row_end << ") bins [" << s.roi.bin_begin << ","
            << s.roi.bin_end << ") min_rows=" << s.min_rows << " median_rows=" << s.median_rows
            << " first=" << fp.median_ms << "ms (n=" << fp.count << ", MAD " << fp.mad_ms << ") full=" << ff.median_ms
            << "ms (n=" << ff.count << ", MAD " << ff.mad_ms << ") attempted=" << s.stats.attempted_runs << '\n';
  return ok;
}

bool different_latency_is_tracked() {
  Sim sim; sim.latency_s = 0.085;
  OpticalMeasurement m(small_cfg());
  for (int guard = 0; guard < 20000 && m.state() != OpticalMeasurement::State::Done &&
                      m.state() != OpticalMeasurement::State::Failed; ++guard) sim.run_field(m);
  const auto s = m.snapshot();
  const auto &fp = s.session.first_pixel.samples;
  return check(s.state == OpticalMeasurement::State::Done && fp.valid && std::abs(fp.median_ms - 85.0) < 30.0,
               "85 ms injected latency is recovered, not a fixed constant");
}

bool generation_change_discards_run_and_recalibrates() {
  Sim sim;
  OpticalMeasurement m(small_cfg());
  // Run until a measurement is under way with at least one completed run.
  int guard = 0;
  while (guard++ < 20000 && !(m.state() == OpticalMeasurement::State::Measuring && m.snapshot().session.completed_runs >= 1))
    sim.run_field(m);
  bool ok = check(m.state() == OpticalMeasurement::State::Measuring, "measuring before the source change");
  const size_t kept = m.snapshot().session.completed_runs;
  for (int i = 0; i < 15; ++i) sim.run_field(m);  // part-way into a run
  sim.decoder = 2;                                 // decoder restarted
  sim.run_field(m);
  auto s = m.snapshot();
  ok &= check(s.state == OpticalMeasurement::State::Calibrating, "calibration restarts after a decoder generation change");
  ok &= check(s.stats.generation_restarts == 1 && s.stats.discarded_runs == 1, "interrupted run discarded and counted");
  ok &= check(s.session.completed_runs == kept, "completed runs survive the change");
  for (guard = 0; guard < 20000 && m.state() != OpticalMeasurement::State::Done && m.state() != OpticalMeasurement::State::Failed; ++guard)
    sim.run_field(m);
  ok &= check(m.state() == OpticalMeasurement::State::Done, "recovers and finishes after recalibration");
  return ok;
}

bool static_picture_fails_with_no_roi() {
  Sim sim; sim.target_follows_state = false;
  auto c = small_cfg(); c.max_calibration_fields = 200;
  OpticalMeasurement m(c);
  for (int guard = 0; guard < 2000 && m.state() == OpticalMeasurement::State::Calibrating; ++guard) sim.run_field(m);
  const auto s = m.snapshot();
  return check(s.state == OpticalMeasurement::State::Failed && s.failure == OpticalMeasurement::Failure::NoRoi,
               "a picture that does not follow the target fails with NoRoi and produces no latency") &&
         check(!s.session.first_pixel.samples.valid, "no latency value without evidence");
}

bool no_target_transitions_never_leaves_calibration() {
  Sim sim;
  OpticalMeasurement m(small_cfg());
  // Lines but no commits: the sequence was never started, so calibration waits without failing.
  sim.next_transition_s = 1e9;
  for (int i = 0; i < 400; ++i) sim.run_field(m);
  return check(m.state() == OpticalMeasurement::State::Calibrating, "waits for the target sequence to start");
}

bool bad_commits_are_rejected() {
  OpticalMeasurement m;
  m.push_commit(true, 0);
  m.push_commit(true, 5'000'000'000);
  m.push_commit(true, 6'000'000'000);   // same state: not a transition
  m.push_commit(false, 4'000'000'000);  // time going backwards
  const auto s = m.snapshot();
  return check(s.stats.commits == 1 && s.stats.rejected_commits == 3, "invalid, repeated and non-monotonic commits are rejected");
}
}  // namespace

int main() {
  bool ok = true;
  ok &= calibrator_finds_rectangle_and_rejects_static_and_mid();
  ok &= full_pipeline_recovers_injected_latency();
  ok &= different_latency_is_tracked();
  ok &= generation_change_discards_run_and_recalibrates();
  ok &= static_picture_fails_with_no_roi();
  ok &= no_target_transitions_never_leaves_calibration();
  ok &= bad_commits_are_rejected();
  std::cout << (ok ? "optical_measurement_tests PASS\n" : "optical_measurement_tests FAIL\n");
  return ok ? 0 : 1;
}
