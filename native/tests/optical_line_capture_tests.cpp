#include "optical_line_capture.h"

#include <array>
#include <cstdint>
#include <iostream>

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
  out.samples_valid = true;
  out.hsync_locked = true;
  return out;
}
bool capture_is_disabled_by_default() {
  kp::OpticalLineCapture capture;
  std::array<uint32_t, 64> pixels{};
  auto source = line(pixels);
  if (!check(!capture.enabled(), "diagnostic capture starts disabled")) return false;
  if (!check(!capture.push(source) && capture.dropped() == 0,
             "disabled capture performs no queue work or drop accounting")) return false;
  capture.set_enabled(true);
  return check(capture.push(source), "diagnostic capture accepts rows after explicit enable");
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
  return check(sample.luma[0] < 8 && sample.luma[4] > 245 && sample.luma[15] < 8,
               "sixteen horizontal luma bins preserve a bright central patch");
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
bool line_sampling_is_decimated_without_counting_drops() {
  kp::OpticalLineCapture capture;
  capture.set_enabled(true);
  std::array<uint32_t, 64> pixels{};
  auto source = line(pixels);
  size_t accepted = 0;
  for (uint64_t index = 0; index < 32; ++index) {
    source.decoder_line_index = index;
    if (capture.push(source)) ++accepted;
  }
  if (!check(accepted == 2, "one of every sixteen decoder lines is sampled")) return false;
  if (!check(capture.dropped() == 0, "intentional line decimation is not reported as queue loss")) return false;
  kp::OpticalLineSample sample;
  size_t drained = 0;
  while (capture.pop(sample)) ++drained;
  return check(drained == 2, "sampled telemetry rows remain drainable");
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
  if (!captures_luma_and_metadata() || !bounded_overflow_and_invalid_rows() ||
      !line_sampling_is_decimated_without_counting_drops() || !disabled_capture_is_inert()) return 1;
  std::cout << "Optical line capture tests passed\n";
  return 0;
}
