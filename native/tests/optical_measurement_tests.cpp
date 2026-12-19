// Synthetic only: a PAL-like field raster with a known delay. No claim of physical accuracy.
#include "optical_measurement.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <memory>
#include <random>

namespace {
struct Scene {
  double dark = 16, light = 235, noise = 0, drift = 0;
  bool target = true, restart = false, stale_opposite = false;
  double field_s = 0.02, line_s = 64e-6, delay_s = 0.150;
  double ramp_s = 0, flicker = 0;
  double second_delay_s = 0;
  double receiver_output_delay_s = 0;
  bool split_target = false;
  int rows = 288;
  bool decoder_restart = false;
};
struct Run { bool accepted; kp::OpticalSessionSummary s; };

Run run(const Scene &sc) {
  auto m = std::make_unique<kp::OpticalMeasurement>();
  std::mt19937 rng(7);
  std::normal_distribution<double> n(0, 1);
  std::vector<double> at;
  double t = 10;
  for (int i = 0; i < 64; ++i) {
    t += sc.stale_opposite
             ? static_cast<double>(8 + 2 * (rng() % 6)) * sc.field_s
             : 0.145 + static_cast<double>(rng() % 200) / 1000;
    at.push_back(t);
    m->record_presented(t, (i & 1) == 0);
  }
  uint64_t field = 0;
  size_t next = 0;
  for (double f = at.front(); f < at.back() + 1.2; f += sc.field_s, ++field)
    for (int r = 0; r < sc.rows; ++r) {
      const double now = f + r * sc.line_s;
      while (next < at.size() && at[next] + sc.delay_s <= now) ++next;
      const size_t staleTransitionIndex = sc.stale_opposite && (field & 1)
          ? static_cast<size_t>(std::upper_bound(at.begin(), at.end(), now - sc.delay_s - 2 * sc.field_s) - at.begin())
          : next;
      kp::OpticalLineSample s;
      s.input_stream_generation = sc.restart && now > at[32] ? 2 : 1;
      s.decoder_instance_generation = sc.decoder_restart && now > at[32] ? 2 : 1;
      s.field_sequence = field;
      s.picture_row = r;
      s.field_parity = static_cast<int8_t>(field & 1);
      s.flags = 2 | 4 | 16 | 32 | 64 | 128;
      s.source_line_time_s = now;
      s.row_completion_time_s = now + 50e-6;
      s.receiver_output_time_s = now + sc.receiver_output_delay_s;
      const double flicker = sc.flicker * std::sin(2.0 * 3.141592653589793 * 12.0 * now);
      // Correlated field noise survives the estimator's spatial bin/row averaging, so this
      // fixture measures the intended temporal plateau instability rather than averaging it away.
      const double fieldNoise = sc.noise * std::sin(static_cast<double>(field) * 1.731);
      for (int b = 0; b < 32; ++b) {
        const bool inside = sc.target && r >= 60 && r < 220 && b >= 8 && b < 24;
        const bool secondPatch = sc.split_target && inside && b >= 16;
        const double delay = secondPatch ? sc.second_delay_s : sc.delay_s;
        const size_t transitionIndex = secondPatch
            ? static_cast<size_t>(std::upper_bound(at.begin(), at.end(), now - delay) - at.begin())
            : staleTransitionIndex;
        const bool white = transitionIndex && ((transitionIndex - 1) & 1) == 0;
        const double transitionElapsed = transitionIndex
            ? now - (at[transitionIndex - 1] + delay) : 1.0;
        const double ramp = sc.ramp_s > 0 ? std::clamp(transitionElapsed / sc.ramp_s, 0.0, 1.0) : 1.0;
        const double target_level = white ? sc.light : sc.dark;
        const double previous_level = transitionIndex > 0 && ((transitionIndex - 2) & 1) == 0 ? sc.light : sc.dark;
        const double v = (inside ? previous_level + (target_level - previous_level) * ramp : sc.dark) +
                         fieldNoise + sc.drift * std::sin(now) + (inside ? flicker : 0.0);
        s.luma[static_cast<size_t>(b)] = static_cast<uint8_t>(std::clamp(v, 0.0, 255.0));
      }
      m->push_line(s);
    }
  const bool ok = m->finish_run();
  return {ok, m->summary()};
}

bool recovers(const char *name, const Scene &sc) {
  const Run r = run(sc);
  const double a = r.s.first_pixel.latest.delay_ms, b = r.s.full_frame.latest.delay_ms;
  const double average = r.s.paired_average.latest.delay_ms;
  const bool ok = r.accepted && r.s.first_pixel.latest.valid && r.s.full_frame.latest.valid &&
                  r.s.paired_average.latest.valid && a > 145 && a < 165 && b > a && b < 205 &&
                  average >= a && average <= b;
  std::cout << (ok ? "ok   " : "FAIL ") << name << ": first " << a << " ms, full " << b << " ms, score "
            << r.s.first_pixel.latest.agreement << '\n';
  return ok;
}
// Injected delay is to the changed line itself: first change sits at the delay, and the last row has been
// refreshed in both parities one frame (two fields) later.
bool quantizes(const char *name, Scene sc, double delay_s) {
  sc.delay_s = delay_s;
  const Run r = run(sc);
  const double d = delay_s * 1000, frame = 2000 * sc.field_s;
  const double a = r.s.first_pixel.latest.delay_ms, b = r.s.full_frame.latest.delay_ms;
  const double average = r.s.paired_average.latest.delay_ms;
  const bool ok = r.s.first_pixel.latest.valid && r.s.full_frame.latest.valid &&
                  r.s.paired_average.latest.valid && a >= d - 1 && a <= d + 4 &&
                  b >= d + frame - 4 && b <= d + frame + 2 && average >= a && average <= b;
  std::cout << (ok ? "ok   " : "FAIL ") << name << " " << d << " ms: first " << a << ", full " << b << '\n';
  return ok;
}
bool characterizes_transitions() {
  Scene ramp;
  ramp.ramp_s = 0.080;
  const Run slow = run(ramp);
  const auto &m = slow.s.first_pixel.latest;
  const bool slow_ok = slow.accepted && m.valid && m.departure_ms > 0 &&
                       m.settled_ms > m.departure_ms && m.contrast > 100 && m.slow_ramp;
  Scene ntscRamp;
  ntscRamp.field_s = 1001.0 / 60000.0;
  ntscRamp.line_s = 63.556e-6;
  ntscRamp.rows = 240;
  ntscRamp.ramp_s = 0.080;
  const Run slowNtsc = run(ntscRamp);
  const auto &ntscMetric = slowNtsc.s.first_pixel.latest;
  const bool ntscSlowOk = slowNtsc.accepted && ntscMetric.valid &&
                          ntscMetric.departure_ms > 0 && ntscMetric.settled_ms > ntscMetric.departure_ms &&
                          ntscMetric.slow_ramp;
  Scene noisy;
  noisy.dark = 100;
  noisy.light = 108;
  noisy.noise = 5.0; // correlated field noise remains visible after spatial aggregation
  const Run low = run(noisy);
  const bool low_ok = low.accepted && low.s.first_pixel.latest.valid &&
                      low.s.first_pixel.latest.low_snr;
  Scene flicker;
  flicker.dark = 40;
  flicker.light = 180;
  // A 12 Hz disturbance is sampled adequately by the 50 Hz PAL field cadence and
  // repeatedly pulls the transition below the 40% band before crossing midpoint again.
  flicker.flicker = 100;
  const Run flick = run(flicker);
  const bool flicker_ok = flick.accepted && flick.s.first_pixel.latest.valid &&
                          flick.s.first_pixel.latest.departure_ms > 0 &&
                          flick.s.first_pixel.latest.multiple_crossings;
  Scene unstable;
  unstable.dark = 40;
  unstable.light = 180;
  unstable.noise = 70; // common-mode variation exceeds the 20% plateau-instability threshold after aggregation
  const Run noisyPlateau = run(unstable);
  const bool plateau_ok = noisyPlateau.accepted && noisyPlateau.s.first_pixel.latest.valid &&
                          noisyPlateau.s.first_pixel.latest.unstable_plateau;
  std::cout << "transition diagnostics: PAL=" << slow_ok << " (departure " << m.departure_ms
            << ", settled " << m.settled_ms << ", contrast " << m.contrast << ", slow " << m.slow_ramp
            << "), NTSC=" << ntscSlowOk << " (departure " << ntscMetric.departure_ms
            << ", settled " << ntscMetric.settled_ms << ", slow " << ntscMetric.slow_ramp
            << "), low-SNR=" << low_ok << " (valid " << low.s.first_pixel.latest.valid
            << ", flag " << low.s.first_pixel.latest.low_snr << "), flicker=" << flicker_ok
            << " (valid " << flick.s.first_pixel.latest.valid << ", departure "
            << flick.s.first_pixel.latest.departure_ms << ", crossings "
            << flick.s.first_pixel.latest.multiple_crossings << "), unstable=" << plateau_ok
            << " (valid " << noisyPlateau.s.first_pixel.latest.valid << ", plateau MAD "
            << noisyPlateau.s.first_pixel.latest.plateau_mad << ", contrast "
            << noisyPlateau.s.first_pixel.latest.contrast << ", flag "
            << noisyPlateau.s.first_pixel.latest.unstable_plateau << ")\n";
  std::cout << ((slow_ok && ntscSlowOk && low_ok && flicker_ok && plateau_ok) ? "ok   " : "FAIL ")
            << "PAL/NTSC slow-ramp, low-SNR, flicker and unstable-plateau diagnostics\n";
  return slow_ok && ntscSlowOk && low_ok && flicker_ok && plateau_ok;
}

bool rejects(const char *name, const Scene &sc) {
  const bool ok = !run(sc).accepted;
  std::cout << (ok ? "ok   " : "FAIL ") << name << '\n';
  return ok;
}
bool rejects_ambiguous_transition_correlation() {
  Scene split;
  split.split_target = true;
  split.second_delay_s = 0.250;
  const Run result = run(split);
  const bool ok = !result.accepted && result.s.first_pixel.latest.ambiguous &&
                  result.s.full_frame.latest.ambiguous;
  std::cout << (ok ? "ok   " : "FAIL ")
            << "two equally responsive regions with different delays are rejected as ambiguous correlation\n";
  return ok;
}

bool rejects_stale_opposite_field() {
  Scene sc;
  sc.stale_opposite = true;
  sc.delay_s = 0.160;  // align transitions to one field parity so every following opposite field is stale
  const Run r = run(sc);
  const bool ok = r.s.first_pixel.latest.valid && !r.s.full_frame.latest.valid;
  std::cout << (ok ? "ok   " : "FAIL ") << "opposite parity present but still pre-transition: first "
            << r.s.first_pixel.latest.valid << ", full " << r.s.full_frame.latest.valid << '\n';
  return ok;
}


bool uses_receiver_output_clock_not_source_sample_clock() {
  Scene sourceOnly;
  const Run source = run(sourceOnly);
  Scene delayedOutput;
  delayedOutput.receiver_output_delay_s = 0.030;
  const Run output = run(delayedOutput);
  const double difference = output.s.first_pixel.latest.delay_ms - source.s.first_pixel.latest.delay_ms;
  const bool ok = source.s.first_pixel.latest.valid && output.s.first_pixel.latest.valid &&
                  difference >= 28.0 && difference <= 32.0;
  std::cout << (ok ? "ok   " : "FAIL ") << "receiver output timestamp adds 30 ms independently of source sample time (delta "
            << difference << " ms)\n";
  return ok;
}


bool accepts_receiver_timestamp_without_source_timestamp() {
  kp::OpticalMeasurement measurement;
  kp::OpticalLineSample sample;
  sample.flags = 2 | 4 | 16 | 64 | 128;
  sample.input_stream_generation = 1;
  sample.decoder_instance_generation = 1;
  sample.field_sequence = 1;
  sample.field_parity = 0;
  sample.picture_row = 20;
  sample.row_completion_time_s = 1.25;
  sample.receiver_output_time_s = 1.25;
  sample.luma.fill(100);
  measurement.push_line(sample);
  const bool ok = measurement.stats().lines_in == 1 &&
                  measurement.stats().rejected_observations == 0;
  std::cout << (ok ? "ok   " : "FAIL ")
            << "receiver-side observation remains valid without source-line timing\n";
  return ok;
}

bool rejects_invalid_raster_metadata() {
  kp::OpticalMeasurement m;
  kp::OpticalLineSample s;
  s.flags = 2 | 4 | 16 | 32 | 64 | 128;
  s.picture_row = 10;
  s.field_sequence = 4;
  s.field_parity = 0;
  s.source_line_time_s = 1.0;
  s.row_completion_time_s = 1.001;
  s.receiver_output_time_s = 1.002;

  s.source_line_time_s = std::numeric_limits<double>::infinity();
  m.push_line(s);  // invalid source timestamp
  s.source_line_time_s = 1.0;
  s.row_completion_time_s = std::numeric_limits<double>::quiet_NaN();
  m.push_line(s);  // invalid completion timestamp
  s.row_completion_time_s = 1.001;
  s.field_parity = -1;
  m.push_line(s);  // invalid parity
  s.field_parity = 0;
  s.picture_row = -1;
  m.push_line(s);  // invalid raster row
  s.picture_row = 10;
  s.receiver_output_time_s = 0;
  m.push_line(s);  // invalid receiver timestamp
  s.receiver_output_time_s = 1.002;
  s.flags = 2 | 4 | 16;
  m.push_line(s);  // missing required receiver timestamp flag
  s.flags = 2 | 4 | 16 | 128 | 8;
  m.push_line(s);  // holdover row
  s.flags = 2 | 4 | 16 | 32 | 64 | 128;

  m.push_line(s);  // first valid observation for this row
  m.push_line(s);  // duplicate row
  s.picture_row = 11;
  s.field_parity = 1;
  m.push_line(s);  // parity cannot change inside a field
  s.field_sequence = 3;
  s.field_parity = 0;
  m.push_line(s);  // field sequence cannot move backwards

  const auto stats = m.stats();
  const bool reasons_ok = stats.rejected_invalid_source_timestamp == 1 &&
      stats.rejected_invalid_completion_timestamp == 1 && stats.rejected_invalid_parity == 1 &&
      stats.rejected_invalid_row == 1 && stats.rejected_invalid_receiver_timestamp == 1 &&
      stats.rejected_missing_flags == 1 && stats.rejected_holdover == 1;
  const bool ok = stats.lines_in == 11 && stats.rejected_observations == 10 && reasons_ok;
  std::cout << (ok ? "ok   " : "FAIL ")
            << "precise metadata, timestamp, holdover, duplicate-row and field-order rejection reasons\n";
  return ok;
}

bool keeps_state_safe() {
  auto m = std::make_unique<kp::OpticalMeasurement>();
  bool ok = !m->finish_run();  // no data, no number
  ok = m->record_presented(1.0, false, false) && !m->record_presented(1.3, true, true) && ok;  // mixed sources
  ok = !m->finish_run() && m->record_presented(2.0, false, true) && ok;  // next run starts clean
  m->abort_run();
  m->clear();
  ok = ok && m->stats().transitions_recorded == 0 && m->summary().completed_runs == 0;
  std::cout << (ok ? "ok   " : "FAIL ") << "mixed sources, empty run, clear\n";
  return ok;
}

bool rejects_invalid_presentation_timestamps() {
  kp::OpticalMeasurement m;
  bool ok = m.record_presented(1.0, false, false);
  ok = !m.record_presented(1.0, true, false) && ok;  // equal timestamp
  ok = !m.record_presented(1.1, false, false) && ok; // repeated state
  ok = !m.record_presented(std::numeric_limits<double>::quiet_NaN(), true, false) && ok;
  ok = m.record_presented(1.2, true, false) && ok;
  ok = !m.record_presented(1.3, false, true) && ok;  // provider changed mid-run: poison it
  ok = !m.record_presented(1.4, false, false) && ok; // poisoned run cannot resume
  ok = !m.finish_run() && ok;
  const auto &stats = m.stats();
  ok = ok && stats.transitions_recorded == 2 && stats.transitions_rejected == 5;
  ok = m.record_presented(2.0, false, true) && ok; // finish_run starts a fresh provider epoch
  std::cout << (ok ? "ok   " : "FAIL ")
            << "non-monotonic, duplicate-state, non-finite and mixed-provider presentation timestamps\n";
  return ok;
}
}  // namespace

int main() {
  bool ok = recovers("clean", {});
  ok = recovers("raised black, dim white", {120, 150}) && ok;
  ok = recovers("low contrast with noise", {90, 110, 5}) && ok;
  ok = recovers("exposure drift", {60, 150, 2, 25}) && ok;
  Scene ntsc;
  ntsc.field_s = 1001.0 / 60000.0;
  ntsc.line_s = 63.556e-6;
  ntsc.rows = 240;
  for (double delay : {0.044, 0.083, 0.150}) {
    ok = quantizes("PAL", {}, delay) && ok;
    ok = quantizes("NTSC", ntsc, delay) && ok;
  }
  ok = rejects("no target", {80, 80, 5, 0, false}) && ok;
  ok = rejects("source restart", {16, 235, 0, 0, true, true}) && ok;
  ok = rejects_stale_opposite_field() && ok;
  Scene decoderRestart;
  decoderRestart.decoder_restart = true;
  ok = rejects("decoder restart", decoderRestart) && ok;
  ok = characterizes_transitions() && ok;
  ok = rejects_ambiguous_transition_correlation() && ok;
  ok = uses_receiver_output_clock_not_source_sample_clock() && ok;
  ok = accepts_receiver_timestamp_without_source_timestamp() && ok;
  ok = rejects_invalid_raster_metadata() && ok;
  ok = keeps_state_safe() && ok;
  ok = rejects_invalid_presentation_timestamps() && ok;
  return ok ? 0 : 1;
}
