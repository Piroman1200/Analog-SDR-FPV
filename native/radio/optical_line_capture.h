// Bounded final-output raster telemetry for the optical loopback diagnostic.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "video.h"

namespace kp {

struct OpticalLineSample {
  static constexpr size_t kLumaBins = 32;
  uint64_t input_stream_generation = 0;
  uint64_t decoder_instance_generation = 0;
  uint64_t field_sequence = 0;
  uint64_t decoder_line_index = 0;
  int32_t picture_row = -1;
  int8_t field_parity = -1;
  uint8_t flags = 0;  // PAL, identity, sync lock, holdover, samples, source-time, completion-time, receiver-time
  double source_line_time_s = 0;       // optional source/adapter clock
  double row_completion_time_s = 0;    // receiver-side row/strip completion clock
  double receiver_output_time_s = 0;   // final selected-mode FrameSink clock
  double line_grid_sample = -1;
  PipelineTiming pipeline_timing{};
  std::array<uint8_t, kLumaBins> luma{};
};

// Single serialized final-output producer, single JNI-side consumer, fixed-capacity queue.
// The frame callback copies 32 luma summaries per output row; capture is inert when disabled.
class OpticalLineCapture {
 public:
  static constexpr size_t kCapacity = 4096;
  bool push(const CompletedLine &line);
  // Capture the final selected-mode raster at the FrameSink boundary. Frame strips are
  // converted to one observation per field row, with source and receiver clocks kept apart.
  bool push_frame(const Frame &frame);
  uint64_t frames_detected() const { return _frames_detected.load(std::memory_order_relaxed); }
  uint64_t frames_rejected() const { return _frames_rejected.load(std::memory_order_relaxed); }
  uint64_t frame_callbacks() const { return _frame_callbacks.load(std::memory_order_relaxed); }
  uint64_t frame_starts() const { return _frame_starts.load(std::memory_order_relaxed); }
  uint64_t frame_continuations() const { return _frame_continuations.load(std::memory_order_relaxed); }
  uint64_t rows_submitted() const { return _rows_submitted.load(std::memory_order_relaxed); }
  uint64_t rows_enqueued() const { return _rows_enqueued.load(std::memory_order_relaxed); }
  uint64_t incomplete_fields() const { return _incomplete_fields.load(std::memory_order_relaxed); }
  uint64_t geometry_rejections() const { return _geometry_rejections.load(std::memory_order_relaxed); }
  uint64_t identity_rejections() const { return _identity_rejections.load(std::memory_order_relaxed); }
  uint64_t continuation_rejections() const { return _continuation_rejections.load(std::memory_order_relaxed); }
  uint64_t queue_rejections() const { return _queue_rejections.load(std::memory_order_relaxed); }
  bool pop(OpticalLineSample &sample);
  uint64_t dropped() const { return _dropped.load(std::memory_order_relaxed); }
  void set_enabled(bool enabled) { _enabled.store(enabled, std::memory_order_release); }
  bool enabled() const { return _enabled.load(std::memory_order_acquire); }
  void clear();
  // Start a new capture epoch without stopping the receiver. The producer is serialized
  // by _frame_mutex; the next accepted frame must begin at raster row zero.
  void begin_capture();

 private:
  std::array<OpticalLineSample, kCapacity> _queue{};
  alignas(64) std::atomic<uint64_t> _write{0};
  alignas(64) std::atomic<uint64_t> _read{0};
  std::atomic<uint64_t> _dropped{0};
  std::atomic<uint64_t> _frames_detected{0}, _frames_rejected{0};
  std::atomic<uint64_t> _frame_callbacks{0}, _frame_starts{0}, _frame_continuations{0};
  std::atomic<uint64_t> _rows_submitted{0}, _rows_enqueued{0}, _incomplete_fields{0};
  std::atomic<uint64_t> _geometry_rejections{0}, _identity_rejections{0};
  std::atomic<uint64_t> _continuation_rejections{0}, _queue_rejections{0};
  std::mutex _frame_mutex;
  uint64_t _output_generation = 1, _output_field_sequence = 0;
  uint64_t _last_input_generation = 0;
  int _last_field_parity = -1, _last_captured_row = -1;
  double _last_source_time = 0;
  bool _have_frame = false, _field_active = false;
  std::atomic<bool> _enabled{false};
};

}  // namespace kp
