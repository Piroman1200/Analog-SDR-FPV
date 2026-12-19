#include "optical_line_capture.h"
#include "decode_queue.h"
#include "diversity.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <utility>
#include <vector>

namespace {
bool check(bool ok, const char *what) {
  if (!ok) std::cerr << "FAIL: " << what << '\n';
  return ok;
}
kp::CompletedLine line(std::array<uint32_t, 64> &pixels) {
  kp::CompletedLine out;
  out.pixels = pixels.data();
  out.width = static_cast<int>(pixels.size());
  out.pal = true;
  out.field_parity = 1;
  out.field_sequence = 42;
  out.picture_row = 123;
  out.decoder_line_index = 464;
  out.input_stream_generation = 7;
  out.decoder_instance_generation = 9;
  out.identity_valid = true;
  out.source_line_time_estimate = 1.25;
  out.source_line_time_valid = true;
  out.row_completion_time_estimate = 1.27;
  out.row_completion_time_valid = true;
  out.pipeline_timing.bank_sequence = 0x12345678;
  out.pipeline_timing.bank_generation = 17;
  out.pipeline_timing.bank_sample_count = 65536;
  out.pipeline_timing.sample_rate_hz = 40000000;
  out.pipeline_timing.adapter_end_us = 250.5;
  out.pipeline_timing.bank_sample_time_estimate_ns = 749500;
  out.pipeline_timing.bank_callback_ns = 1000000;
  out.pipeline_timing.bank_enqueue_ns = 1100000;
  out.pipeline_timing.dsp_dequeue_ns = 1300000;
  out.pipeline_timing.demod_start_ns = 1400000;
  out.pipeline_timing.demod_complete_ns = 1800000;
  out.pipeline_timing.decode_enqueue_ns = 1810000;
  out.pipeline_timing.decode_dequeue_ns = 1900000;
  out.pipeline_timing.decode_start_ns = 1910000;
  out.pipeline_timing.line_callback_ns = 2000000;
  out.line_grid_sample = 2500.5;
  out.samples_valid = true;
  out.hsync_locked = true;
  return out;
}
bool captures_luma_and_metadata() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::array<uint32_t, 64> pixels{};
  pixels.fill(0xff000000u);
  for (int x = 16; x < 48; ++x) pixels[static_cast<size_t>(x)] = 0xfffefefeu;
  auto source = line(pixels);
  if (!check(capture.push(source), "valid decoded line is captured when enabled")) return false;
  kp::OpticalLineSample sample;
  if (!check(capture.pop(sample), "captured line can be drained")) return false;
  if (!check(sample.input_stream_generation == 7 && sample.decoder_instance_generation == 9 &&
             sample.field_sequence == 42 && sample.picture_row == 123 && sample.field_parity == 1,
             "decoder identity and raster coordinates are preserved")) return false;
  if (!check((sample.flags & 0x66u) == 0x66u, "identity, sync and timestamp validity flags are preserved")) return false;
  if (!check(sample.source_line_time_s == 1.25 && sample.row_completion_time_s == 1.27,
             "source and completion timestamps remain distinct")) return false;
  const auto &timing = sample.pipeline_timing;
  if (!check(timing.bank_sequence == 0x12345678 && timing.bank_generation == 17 &&
             timing.bank_sample_count == 65536 && timing.sample_rate_hz == 40000000 &&
             timing.adapter_end_us == 250.5 && timing.bank_sample_time_estimate_ns == 749500,
             "the emitting bank identity, sample count, rate and raw/derived adapter times are preserved")) return false;
  if (!check(timing.bank_callback_ns == 1000000 && timing.bank_enqueue_ns == 1100000 &&
             timing.dsp_dequeue_ns == 1300000 && timing.demod_start_ns == 1400000 &&
             timing.demod_complete_ns == 1800000 && timing.decode_enqueue_ns == 1810000 &&
             timing.decode_dequeue_ns == 1900000 && timing.decode_start_ns == 1910000 &&
             timing.line_callback_ns == 2000000,
             "each host pipeline boundary is copied without changing its clock values")) return false;
  if (!check(sample.line_grid_sample == 2500.5, "the decoder sample-grid coordinate is preserved")) return false;
  if (!check(timing.bank_callback_ns < timing.bank_enqueue_ns &&
             timing.bank_enqueue_ns < timing.dsp_dequeue_ns &&
             timing.dsp_dequeue_ns < timing.demod_start_ns &&
             timing.demod_start_ns < timing.demod_complete_ns &&
             timing.demod_complete_ns < timing.decode_enqueue_ns &&
             timing.decode_enqueue_ns < timing.decode_dequeue_ns &&
             timing.decode_dequeue_ns < timing.decode_start_ns &&
             timing.decode_start_ns < timing.line_callback_ns,
             "host pipeline events remain ordered in their shared monotonic clock domain")) return false;
  return check(sample.luma[0] < 8 && sample.luma[8] > 245 && sample.luma[31] < 8,
               "thirty-two horizontal luma bins preserve a narrow bright central patch");
}
bool decode_queue_stamps_actual_enqueue_and_respects_opt_in() {
  kp::DecodeQueue queue;
  std::atomic<bool> stop{false};
  auto traced = queue.blank();
  const int64_t callback_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
  traced.pipeline_timing.bank_sequence = 42;
  traced.pipeline_timing.bank_generation = 3;
  traced.pipeline_timing.bank_callback_ns = callback_ns;
  queue.push(std::move(traced));

  kp::DemodBlock decoded;
  if (!check(queue.pop(decoded, 0, stop), "traced decode block is dequeued")) return false;
  if (!check(decoded.pipeline_timing.bank_sequence == 42 &&
             decoded.pipeline_timing.bank_generation == 3,
             "bank identity survives decode queue insertion")) return false;
  if (!check(decoded.pipeline_timing.decode_enqueue_ns >= callback_ns &&
             decoded.pipeline_timing.decode_enqueue_ns > 0,
             "decode enqueue timestamp is taken at actual queue insertion")) return false;
  queue.recycle(std::move(decoded));

  auto untraced = queue.blank();
  untraced.pipeline_timing.bank_sequence = 43;
  queue.push(std::move(untraced));
  if (!check(queue.pop(decoded, 0, stop), "untraced decode block is dequeued")) return false;
  if (!check(decoded.pipeline_timing.bank_sequence == 43 &&
             decoded.pipeline_timing.decode_enqueue_ns == 0,
             "untraced blocks retain identity without collecting timing")) return false;
  queue.recycle(std::move(decoded));
  return true;
}
bool bounded_overflow_and_invalid_rows() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::array<uint32_t, 64> pixels{};
  auto source = line(pixels);
  for (size_t i = 0; i < kp::OpticalLineCapture::kCapacity; ++i)
    if (!capture.push(source)) return false;
  if (!check(!capture.push(source), "full queue drops rather than blocking or overwriting")) return false;
  if (!check(capture.dropped() == 1, "queue overflow is counted")) return false;
  kp::CompletedLine invalid = source;
  invalid.width = 0;
  if (!check(!capture.push(invalid) && capture.dropped() == 2,
             "invalid line is rejected and counted")) return false;
  kp::OpticalLineSample sample;
  size_t drained = 0;
  while (capture.pop(sample)) ++drained;
  return check(drained == kp::OpticalLineCapture::kCapacity,
               "all accepted records drain exactly once");
}
bool every_completed_line_is_preserved() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::array<uint32_t, 64> pixels{};
  auto source = line(pixels);
  size_t accepted = 0;
  for (uint64_t index = 0; index < 32; ++index) {
    source.decoder_line_index = index;
    if (capture.push(source)) ++accepted;
  }
  if (!check(accepted == 32, "every completed decoder line is captured")) return false;
  if (!check(capture.dropped() == 0, "intentional decimation is removed and no rows are lost")) return false;
  kp::OpticalLineSample sample;
  size_t drained = 0;
  while (capture.pop(sample)) ++drained;
  return check(drained == 32, "all raster rows remain drainable in source order");
}
bool sustained_rate_drain_has_headroom(uint64_t line_rate) {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::array<uint32_t, 64> pixels{};
  auto source = line(pixels);
  constexpr uint64_t kDurationUs = 30'000'000;
  constexpr uint64_t kPollUs = 66'000;
  constexpr size_t kDrainBatch = 2048;
  uint64_t next_poll_us = kPollUs;
  uint64_t poll_number = 1;
  size_t max_backlog = 0;
  size_t max_residual = 0;
  bool previous_poll_left_backlog = false;
  size_t drained = 0;

  // Deterministic producer/consumer cadence model: real PAL/NTSC row arrival times,
  // 66 ms effective polling (33 ms delay plus 33 ms processing budget), and repeatable 150 ms / 100 ms service intervals to model scheduler stalls.
  for (uint64_t index = 0;; ++index) {
    const uint64_t arrival_us = (index * 1'000'000) / line_rate;
    if (arrival_us >= kDurationUs) break;
    source.decoder_line_index = index;
    if (!capture.push(source)) return check(false, "sustained PAL/NTSC producer never overflows");

    if (arrival_us >= next_poll_us) {
      const size_t backlog = static_cast<size_t>(index + 1) - drained;
      if (backlog > max_backlog) max_backlog = backlog;
      kp::OpticalLineSample sample;
      size_t batch = 0;
      while (batch < kDrainBatch && capture.pop(sample)) { ++batch; ++drained; }
      const size_t residual = backlog - batch;
      if (residual > max_residual) max_residual = residual;
      if (previous_poll_left_backlog && residual != 0)
        return check(false, "a delayed poll's residual backlog clears by the next poll");
      previous_poll_left_backlog = residual != 0;

      ++poll_number;
      const uint64_t interval_us = (poll_number % 61 == 0) ? 150'000 :
                                   (poll_number % 173 == 0) ? 100'000 : kPollUs;
      next_poll_us += interval_us;
    }
  }

  kp::OpticalLineSample sample;
  while (capture.pop(sample)) ++drained;
  const size_t produced = static_cast<size_t>((kDurationUs * line_rate) / 1'000'000);
  if (!check(drained == produced, "all sustained PAL/NTSC-rate rows drain exactly once")) return false;
  if (!check(capture.dropped() == 0, "sustained PAL/NTSC polling has no queue drops")) return false;
  if (!check(max_residual < kp::OpticalLineCapture::kCapacity,
             "residual backlog after a delayed poll remains bounded")) return false;
  return check(max_backlog < kp::OpticalLineCapture::kCapacity,
               "queue remains bounded through periodic 150 ms and 100 ms poll stalls");
}
bool sustained_pal_ntsc_rate_drain_has_headroom() {
  constexpr uint64_t kPalLinesPerSecond = 15'625;
  constexpr uint64_t kNtscLinesPerSecond = 15'734;
  return sustained_rate_drain_has_headroom(kPalLinesPerSecond) &&
         sustained_rate_drain_has_headroom(kNtscLinesPerSecond);
}
bool every_selected_mode_supports_final_raster_capture() {
  return check(kp::optical_line_capture_supported(kp::Diversity::Off), "Off supports single-raster optical capture") &&
         check(kp::optical_line_capture_supported(kp::Diversity::Combine), "Combine supports single-raster optical capture") &&
         check(kp::optical_line_capture_supported(kp::Diversity::Best), "Best supports single-raster optical capture") &&
         check(kp::optical_line_capture_supported(kp::Diversity::Fusion), "Fusion captures its assembled FrameSink raster");
}

bool captures_final_frame_strips_with_separate_clocks() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::vector<uint32_t> pixels(64u * 576u, 0xff202020u);
  for (int y = 0; y < 576; ++y)
    for (int x = 16; x < 48; ++x)
      pixels[static_cast<size_t>(y) * 64u + static_cast<size_t>(x)] = 0xffeeeeeeu;
  const kp::Frame first{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32, {1.0, 1.02}, 1, 0, 1, 1, true};
  const kp::Frame second{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64, {1.02, 1.04}, 1, 0, 1, 1, true};
  if (!check(capture.push_frame(first), "first final-output strip is captured")) return false;
  if (!check(capture.push_frame(second), "next final-output strip is captured")) return false;
  if (!check(capture.frames_detected() == 1 && capture.frames_rejected() == 0,
             "one output field is counted independently from its two strips")) return false;
  kp::OpticalLineSample sample;
  size_t rows = 0;
  bool source_clock = false, receiver_clock = false, same_field = true;
  while (capture.pop(sample)) {
    if (rows == 0) source_clock = sample.source_line_time_s >= 1.0 && sample.source_line_time_s <= 1.02;
    receiver_clock = receiver_clock || sample.receiver_output_time_s > 0;
    same_field = same_field && sample.field_sequence == 1 && sample.field_parity == 0;
    ++rows;
  }
  return check(rows == 32 && source_clock && receiver_clock && same_field,
               "all 32 rows retain source timestamps, receiver timestamps and one field identity");
}



bool keeps_one_output_field_across_a_b_decoder_switch() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::vector<uint32_t> pixels(64u * 64u, 0xff303030u);
  const kp::Frame a{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32,
                    {1.0, 1.02}, 10, 0, 7, 101, true};
  // The replacement decoder's local parity can differ. The final output field identity
  // remains anchored to the first strip; source-local parity must not split that field.
  const kp::Frame b{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64,
                    {1.02, 1.04}, 2, 1, 7, 202, true};
  if (!check(capture.push_frame(a), "capture first strip from decoder A")) return false;
  if (!check(capture.push_frame(b), "continue same output field from decoder B")) return false;
  kp::OpticalLineSample sample;
  size_t rows = 0;
  bool stable_identity = true;
  while (capture.pop(sample)) {
    stable_identity = stable_identity && sample.input_stream_generation == 7 &&
                      sample.decoder_instance_generation == 1 && sample.field_sequence == 1 &&
                      sample.field_parity == 0;
    ++rows;
  }
  return check(rows == 32 && stable_identity && capture.frames_detected() == 1 &&
               capture.frames_rejected() == 0 && capture.dropped() == 0,
               "A/B decoder-local sequence/parity changes do not split or reject the selected output field");
}


bool captures_consecutive_fields_with_alternating_parity() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::vector<uint32_t> pixels(64u * 64u, 0xff303030u);
  const kp::Frame even_first{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32,
                             {1.0, 1.02}, 1, 0, 7, 101, true};
  const kp::Frame even_last{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64,
                            {1.02, 1.04}, 1, 0, 7, 101, true};
  const kp::Frame odd_first{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32,
                            {1.02, 1.04}, 2, 1, 7, 202, true};
  const kp::Frame odd_last{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64,
                           {1.04, 1.06}, 2, 1, 7, 202, true};
  if (!check(capture.push_frame(even_first) && capture.push_frame(even_last),
             "first parity field is captured")) return false;
  if (!check(capture.push_frame(odd_first) && capture.push_frame(odd_last),
             "second parity field is captured")) return false;
  kp::OpticalLineSample sample;
  size_t even_rows = 0, odd_rows = 0;
  bool identities_ordered = true;
  while (capture.pop(sample)) {
    if (sample.field_parity == 0 && sample.field_sequence == 1) ++even_rows;
    else if (sample.field_parity == 1 && sample.field_sequence == 2) ++odd_rows;
    else identities_ordered = false;
  }
  return check(even_rows == 32 && odd_rows == 32 && identities_ordered &&
               capture.frames_detected() == 2 && capture.frames_rejected() == 0,
               "two complete fields retain alternating parity and independent output identities");
}



bool captures_receiver_output_when_source_clock_is_unknown() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::vector<uint32_t> pixels(64u * 64u, 0xff404040u);
  const kp::Frame frame{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 64,
                        {0.0, 0.0}, 3, 1, 0, 7, true};
  if (!check(capture.push_frame(frame), "capture final output with unavailable source-line timing")) return false;
  kp::OpticalLineSample sample;
  if (!check(capture.pop(sample), "drain receiver-timed row with unknown source clock")) return false;
  return check((sample.flags & 0x80u) != 0 && (sample.flags & 0x40u) != 0 && (sample.flags & 0x20u) == 0 &&
               sample.receiver_output_time_s > 0 && sample.source_line_time_s == 0 &&
               capture.frames_detected() == 1,
               "receiver output timing remains usable while optional source timestamps stay explicitly absent");
}


bool capture_enable_mid_field_resynchronizes_at_next_row_zero() {
  kp::OpticalLineCapture capture;
  capture.begin_capture();
  capture.set_enabled(true);
  std::vector<uint32_t> pixels(64u * 64u, 0xff303030u);
  const kp::Frame continuation_before_start{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64,
                                             {1.0, 1.02}, 1, 0, 7, 11, true};
  const kp::Frame first_strip{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32,
                              {1.02, 1.04}, 2, 0, 7, 12, true};
  const kp::Frame final_strip{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64,
                              {1.04, 1.06}, 2, 0, 7, 12, true};
  if (!check(!capture.push_frame(continuation_before_start),
             "a mid-field continuation is rejected when capture starts without row zero")) return false;
  if (!check(capture.push_frame(first_strip) && capture.push_frame(final_strip),
             "capture resumes and completes the next row-zero field")) return false;
  return check(capture.frame_callbacks() == 3 && capture.frame_starts() == 1 &&
               capture.frame_continuations() == 2 && capture.frames_detected() == 1 &&
               capture.continuation_rejections() == 1 && capture.rows_submitted() == 32 &&
               capture.rows_enqueued() == 32 && capture.dropped() == 0,
               "frame callbacks, starts, continuations, rejected prefix and queued rows are counted separately");
}

bool incomplete_output_fields_are_reported() {
  kp::OpticalLineCapture capture;
  capture.begin_capture();
  capture.set_enabled(true);
  std::vector<uint32_t> pixels(64u * 64u, 0xff303030u);
  const kp::Frame first_a{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32,
                          {1.0, 1.02}, 1, 0, 7, 11, true};
  const kp::Frame first_b{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 0, 32,
                          {1.02, 1.04}, 2, 1, 7, 12, true};
  const kp::Frame final_b{reinterpret_cast<const uint8_t *>(pixels.data()), 64, 64, 32, 64,
                          {1.04, 1.06}, 2, 1, 7, 12, true};
  return check(capture.push_frame(first_a) && capture.push_frame(first_b) &&
               capture.push_frame(final_b) && capture.incomplete_fields() == 1 &&
               capture.frames_detected() == 1 && capture.rows_enqueued() == 48,
               "a new row-zero field reports the prior incomplete field instead of hiding it");
}

bool disabled_capture_is_inert() {
  kp::OpticalLineCapture capture;
  std::array<uint32_t, 64> pixels{};
  auto source = line(pixels);
  if (!check(!capture.push(source), "capture is disabled by default")) return false;
  if (!check(capture.dropped() == 0, "disabled capture does not count ordinary decoder lines as drops")) return false;
  capture.set_enabled(true);
  if (!check(capture.push(source), "capture can be enabled")) return false;
  capture.set_enabled(false);
  if (!check(!capture.push(source), "capture stops accepting rows when disabled")) return false;
  return check(capture.dropped() == 0, "disabled rows are not counted as queue overflow");
}
}
int main() {
  if (!captures_luma_and_metadata() || !decode_queue_stamps_actual_enqueue_and_respects_opt_in() ||
      !bounded_overflow_and_invalid_rows() || !every_completed_line_is_preserved() ||
      !sustained_pal_ntsc_rate_drain_has_headroom() || !every_selected_mode_supports_final_raster_capture() ||
      !captures_final_frame_strips_with_separate_clocks() || !keeps_one_output_field_across_a_b_decoder_switch() ||
      !captures_consecutive_fields_with_alternating_parity() || !captures_receiver_output_when_source_clock_is_unknown() ||
      !capture_enable_mid_field_resynchronizes_at_next_row_zero() || !incomplete_output_fields_are_reported() ||
      !disabled_capture_is_inert()) return 1;
  std::cout << "Optical line capture tests passed\n";
  return 0;
}
