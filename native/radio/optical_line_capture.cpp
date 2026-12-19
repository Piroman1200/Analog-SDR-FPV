#include "optical_line_capture.h"

#include <chrono>
#include <cmath>

namespace kp {

bool OpticalLineCapture::push(const CompletedLine &line) {
  if (!_enabled.load(std::memory_order_relaxed)) return false;
  // Keep every completed line: row identity and line timestamps are needed to distinguish first-pixel
  // arrival from complete-ROI coverage. The queue is bounded and overflow is explicit.
  if (!line.pixels || line.width < static_cast<int>(OpticalLineSample::kLumaBins) ||
      line.width > 4096) {
    _dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  const uint64_t write = _write.load(std::memory_order_relaxed);
  const uint64_t read = _read.load(std::memory_order_acquire);
  if (write - read >= kCapacity) {
    _dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  OpticalLineSample sample;
  sample.input_stream_generation = line.input_stream_generation;
  sample.decoder_instance_generation = line.decoder_instance_generation;
  sample.field_sequence = line.field_sequence;
  sample.decoder_line_index = line.decoder_line_index;
  sample.picture_row = static_cast<int32_t>(line.picture_row);
  sample.field_parity = static_cast<int8_t>(line.field_parity);
  sample.flags = static_cast<uint8_t>((line.pal ? 1u : 0u) |
      (line.identity_valid ? 2u : 0u) | (line.hsync_locked ? 4u : 0u) |
      (line.holdover ? 8u : 0u) | (line.samples_valid ? 16u : 0u) |
      (line.source_line_time_valid ? 32u : 0u) |
      (line.row_completion_time_valid ? 64u : 0u) | 128u);
  sample.source_line_time_s = line.source_line_time_valid ? line.source_line_time_estimate : 0.0;
  sample.row_completion_time_s = line.row_completion_time_valid ? line.row_completion_time_estimate : 0.0;
  sample.receiver_output_time_s = static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count()) * 1e-9;
  sample.line_grid_sample = line.line_grid_sample;
  sample.pipeline_timing = line.pipeline_timing;

  // Frame pixels are byte-ordered RGBX. Thirty-two horizontal luma bins preserve enough spatial
  // detail for coarse ROI classification while keeping the diagnostic record compact.
  for (size_t bin = 0; bin < OpticalLineSample::kLumaBins; ++bin) {
    const int begin = static_cast<int>((static_cast<int64_t>(line.width) * bin) /
                                       OpticalLineSample::kLumaBins);
    const int end = static_cast<int>((static_cast<int64_t>(line.width) * (bin + 1)) /
                                     OpticalLineSample::kLumaBins);
    uint64_t sum = 0;
    for (int x = begin; x < end; ++x) {
      const uint32_t p = line.pixels[x];
      const uint32_t red = p & 0xffu;
      const uint32_t green = (p >> 8) & 0xffu;
      const uint32_t blue = (p >> 16) & 0xffu;
      sum += (77u * red + 150u * green + 29u * blue) >> 8;
    }
    sample.luma[bin] = static_cast<uint8_t>(sum / static_cast<uint64_t>(end - begin));
  }

  _queue[write % kCapacity] = sample;
  _write.store(write + 1, std::memory_order_release);
  return true;
}


bool OpticalLineCapture::push_frame(const Frame &frame) {
  if (!_enabled.load(std::memory_order_acquire)) return false;
  std::lock_guard<std::mutex> frame_lock(_frame_mutex);
  const double source_first = frame.times.t_first;
  const double source_last = frame.times.t_last;
  if (!frame.data || frame.width < static_cast<int>(OpticalLineSample::kLumaBins) ||
      frame.width > 4096 || frame.height < 2 || frame.height > 576 ||
      frame.y0 < 0 || frame.y1 <= frame.y0 || frame.y1 > frame.height ||
      !frame.identity_valid || frame.field_sequence == 0 ||
      (frame.field_parity != 0 && frame.field_parity != 1)) {
    _frames_rejected.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  bool source_time_valid = std::isfinite(source_first) && std::isfinite(source_last) &&
                           source_first > 0 && source_last >= source_first;
  // Interlaced fields begin on alternating raster rows: parity 0 starts at y=0,
  // parity 1 at y=1. Waiting only for y=0 silently drops every odd field and leaves
  // optical analysis with a single field (the historical one-frame symptom).
  if (frame.y0 <= 1) {
    const bool new_source = !_have_frame ||
        frame.input_stream_generation != _last_input_generation;
    if (new_source && _have_frame) {
      ++_output_generation;
      if (_output_generation == 0) ++_output_generation;
      _output_field_sequence = 0;
    }
    ++_output_field_sequence;
    if (_output_field_sequence == 0) ++_output_field_sequence;
    // A source-clock regression invalidates only the optional source-time metadata. The
    // receiver output timestamp remains valid and is the clock used by the optical estimator.
    if (!new_source && source_time_valid && _last_source_time > 0 &&
        source_first <= _last_source_time)
      source_time_valid = false;
    _last_captured_row = -1;
    _have_frame = true;
    _last_field_parity = frame.field_parity;
    _last_input_generation = frame.input_stream_generation;
    _last_source_time = source_time_valid ? source_first : 0;
  } else if (!_have_frame || frame.field_parity != _last_field_parity ||
             frame.input_stream_generation != _last_input_generation) {
    _frames_rejected.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  const int first_row = frame.y0 / 2;
  const int last_row = (frame.y1 - 1) / 2;
  const int field_rows = frame.height / 2;
  if (first_row < 0 || last_row < first_row || last_row >= field_rows) {
    _frames_rejected.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  const int64_t receiver_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
  const double receiver_time = static_cast<double>(receiver_ns) * 1e-9;
  bool accepted_any = false;
  for (int y = frame.y0; y < frame.y1; ++y) {
    if ((y & 1) != frame.field_parity) continue;
    const int row = y / 2;
    // A strip can start on the second line of a doubled row. Never emit that row twice.
    if (row <= _last_captured_row) continue;
    const double fraction = last_row > first_row
        ? static_cast<double>(row - first_row) / static_cast<double>(last_row - first_row)
        : 0.0;
    const double source_time = source_time_valid
        ? source_first + (source_last - source_first) * fraction : 0.0;
    const auto *pixels = reinterpret_cast<const uint32_t *>(
        frame.data + static_cast<std::size_t>(y) * static_cast<std::size_t>(frame.width) * 4u);
    OpticalLineSample sample;
    sample.input_stream_generation = frame.input_stream_generation;
    // The final selected-mode stream can switch between independent A/B decoders. Use
    // one monotonic output identity rather than letting source-local counters split a field.
    sample.decoder_instance_generation = _output_generation;
    sample.field_sequence = _output_field_sequence;
    sample.decoder_line_index = static_cast<uint64_t>(row);
    sample.picture_row = row;
    sample.field_parity = static_cast<int8_t>(frame.field_parity);
    sample.flags = static_cast<uint8_t>((frame.height == 576 ? 1u : 0u) |
        2u | 4u | 16u | 64u | 128u | (source_time_valid ? 32u : 0u));
    sample.source_line_time_s = source_time;
    sample.row_completion_time_s = receiver_time;
    sample.receiver_output_time_s = receiver_time;
    sample.line_grid_sample = -1.0;
    for (size_t bin = 0; bin < OpticalLineSample::kLumaBins; ++bin) {
      const int begin = static_cast<int>((static_cast<int64_t>(frame.width) * bin) /
                                         OpticalLineSample::kLumaBins);
      const int end = static_cast<int>((static_cast<int64_t>(frame.width) * (bin + 1)) /
                                       OpticalLineSample::kLumaBins);
      uint64_t sum = 0;
      for (int x = begin; x < end; ++x) {
        const uint32_t p = pixels[x];
        const uint32_t red = p & 0xffu;
        const uint32_t green = (p >> 8) & 0xffu;
        const uint32_t blue = (p >> 16) & 0xffu;
        sum += (77u * red + 150u * green + 29u * blue) >> 8;
      }
      sample.luma[bin] = static_cast<uint8_t>(sum / static_cast<uint64_t>(end - begin));
    }

    const uint64_t write = _write.load(std::memory_order_relaxed);
    const uint64_t read = _read.load(std::memory_order_acquire);
    if (write - read >= kCapacity) {
      _dropped.fetch_add(1, std::memory_order_relaxed);
      continue;
    }
    _queue[write % kCapacity] = sample;
    _write.store(write + 1, std::memory_order_release);
    _last_captured_row = row;
    accepted_any = true;
  }
  if (frame.finished()) _frames_detected.fetch_add(1, std::memory_order_relaxed);
  return accepted_any;
}

bool OpticalLineCapture::pop(OpticalLineSample &sample) {
  const uint64_t read = _read.load(std::memory_order_relaxed);
  const uint64_t write = _write.load(std::memory_order_acquire);
  if (read == write) return false;
  sample = _queue[read % kCapacity];
  _read.store(read + 1, std::memory_order_release);
  return true;
}

void OpticalLineCapture::clear() {
  // Call only while the producer is stopped (radio closed) and no consumer is polling.
  _read.store(0, std::memory_order_relaxed);
  _write.store(0, std::memory_order_relaxed);
  _dropped.store(0, std::memory_order_relaxed);
  _frames_detected.store(0, std::memory_order_relaxed);
  _frames_rejected.store(0, std::memory_order_relaxed);
  { std::lock_guard<std::mutex> lock(_frame_mutex); _output_generation = 1; _output_field_sequence = 0; _last_input_generation = 0; _last_field_parity = -1; _last_captured_row = -1; _last_source_time = 0; _have_frame = false; }
  _enabled.store(false, std::memory_order_relaxed);
}

}  // namespace kp
