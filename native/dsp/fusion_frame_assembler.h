// FUS-008: assemble selected completed field rows into the existing FrameSink contract.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include "deinterlace.h"
#include "fusion_line_runtime.h"
#include "video.h"

namespace kp::fusion {

struct FusionAssemblerDiagnostics {
  uint64_t accepted_rows = 0;
  uint64_t rejected_rows = 0;
  uint64_t invalid_rows = 0;
  uint64_t field_start_rejections = 0;
  uint64_t row_order_rejections = 0;
  uint64_t published_batches = 0;
  uint64_t completed_fields = 0;
  uint64_t aborted_fields = 0;
  uint64_t filled_rows = 0;
  uint64_t gap_1 = 0, gap_2 = 0, gap_3_5 = 0, gap_6_plus = 0;
  int64_t last_gap_expected = -1, last_gap_received = -1;
  int last_gap_previous_output = 0, last_gap_current_output = 0;
  int active_rows = 0;
  bool waiting_for_row_zero = false;
  int last_reject = 0;  // 0 none, 1 invalid input, 2 waiting for clean row-zero restart, 3 row discontinuity
};

// Converts selected/fused decoder rows into the FrameSink contract emitted by FrontEnd.
// Match its kStripRows batching and PictureOpts::smooth_lines behaviour. A/B decoder
// generations and field_sequence counters are source-local, not output-field identity.
class FusionFieldAssembler {
 public:
  // Gaps up to this many missing rows are reconstructed from the last accepted row.
  // Larger gaps remain fatal. Configure before the decoder callback starts.
  void set_max_gap_rows(int rows) noexcept { _max_gap_rows = std::clamp(rows, 0, 32); }
  void set_output_generation(uint64_t generation) noexcept { _output_generation = generation; }
  void set_diagnostics_enabled(bool enabled) noexcept { _diagnostics_enabled = enabled; }
  void reset_diagnostics() noexcept {
    _diagnostics = FusionAssemblerDiagnostics{};
    _diagnostics.active_rows = _next_row;
    _diagnostics.waiting_for_row_zero = _require_row_zero;
    _diagnostics_enabled = true;
  }

  // Allocate both the field and output buffers, and warm the deinterlacer's scratch storage
  // before the completed-row callback starts. No allocation is needed in push().
  void prepare(int max_width = kFusionLineMaxWidth) {
    _prepared = false;
    _max_width = std::clamp(max_width, 1, kFusionLineMaxWidth);
    _field_pixels.resize(static_cast<std::size_t>(_max_width) * 288u);
    _pixels.resize(static_cast<std::size_t>(_max_width) * 576u);
    _deinterlacer.smooth(reinterpret_cast<const uint8_t *>(_field_pixels.data()), true,
                         _max_width, 288, reinterpret_cast<uint8_t *>(_pixels.data()), 0, 2);
    _prepared = true;
  }

  // Exceptions must never escape the dedicated Fusion worker's row callback.
  bool push(const FusionRuntimeResult &result, std::span<const uint32_t> pixels,
            const FrameSink &sink, bool strips = true, bool smooth_lines = false) noexcept {
    try {
      return push_impl(result, pixels, sink, strips, smooth_lines);
    } catch (...) {
      reject(1);
      return false;
    }
  }

 private:
  bool push_impl(const FusionRuntimeResult &result, std::span<const uint32_t> pixels,
                 const FrameSink &sink, bool strips, bool smooth_lines) {
    if (result.output == FusionRuntimeOutput::None || pixels.data() == nullptr || !sink ||
        !buffers_ready() || result.width <= 0 || result.width > _max_width ||
        pixels.size() < static_cast<std::size_t>(result.width) ||
        result.field_parity < 0 || result.field_parity > 1 ||
        result.picture_row < 0 || !std::isfinite(result.source_time_seconds)) {
      reject(1);
      return false;
    }

    const int height = result.pal ? 576 : 484;
    const int field_rows = height / 2;
    // Inactive state retains the previous field's final row/height until a new
    // identity is installed below (PAL -> NTSC is therefore allowed here).
    if (result.picture_row >= field_rows ||
        (_active && (_next_row <= 0 || _next_row >= field_rows)) ||
        _part_y < 0 || _part_y > 576) {
      reject(1);
      return false;
    }

    // Output-field identity uses shared stream generation and decoded field coordinates.
    // Decoder-local counters can change on an A/B switch, so same-parity row-zero restarts
    // are distinguished using source-local sequence when stable, otherwise elapsed field time.
    const bool same_field_coordinates = _active && result.pal == _pal &&
        result.input_generation == _input_generation && result.width == _width;
    const bool row_zero_restart = result.picture_row == 0 && same_field_coordinates;
    const double field_period_s = result.pal ? 0.020 : (1.0 / 59.94);
    // A/B decoder switches can change source-local parity mid-field. Preserve the first
    // strip's output parity while row order continues. A row-zero restart is a new field
    // only when the same decoder advances its sequence/parity or enough common-clock time
    // has elapsed; this distinguishes a real restart from a duplicate row zero on A/B switch.
    const bool sequence_advanced = result.decoder_generation == _decoder_generation &&
        result.field_sequence != 0 && _field_sequence != 0 &&
        result.field_sequence != _field_sequence;
    const bool time_advanced = _field_start_time_valid &&
        std::isfinite(result.source_time_seconds) &&
        result.source_time_seconds - _field_start_time >= field_period_s * 0.75;
    const bool parity_advanced_same_decoder = result.field_parity != _field_parity &&
        result.decoder_generation == _decoder_generation;
    const bool row_zero_new_field = row_zero_restart &&
        (sequence_advanced || time_advanced || parity_advanced_same_decoder);
    const bool new_field = !_active || result.pal != _pal ||
        result.input_generation != _input_generation ||
        result.width != _width || row_zero_new_field;

    if (new_field) {
      // Never mix rows across field identity changes. During initial acquisition or a
      // clean identity transition, however, the first usable row may be mid-field. Seed
      // the unseen prefix from that row so output can resume immediately instead of
      // rejecting every row until the next row-zero boundary.
      if (result.picture_row != 0 && _require_row_zero) {
        reject(2);
        return false;
      }
      // A new identity aborts any incomplete previous field before starting a fresh buffer.
      if (_active && _next_row > 0) if (_diagnostics_enabled) ++_diagnostics.aborted_fields;
      _width = result.width;
      _height = height;
      _pal = result.pal;
      _field_parity = result.field_parity;
      _input_generation = result.input_generation;
      ++_output_field_sequence;
      if (_output_field_sequence == 0) ++_output_field_sequence;
      _next_row = 0;
      _part_y = 0;
      _last_source_time = 0;
      _field_start_time = result.source_time_seconds;
      _field_start_time_valid = std::isfinite(result.source_time_seconds);
      _field_sequence = result.field_sequence;
      _decoder_generation = result.decoder_generation;
      _timing_valid = true;
      _strips = strips;
      _smooth_lines = smooth_lines;
      _active = true;
      _require_row_zero = false;
      if (result.picture_row > 0) {
        for (int missing = 0; missing < result.picture_row; ++missing) {
          if (!copy_input_row(static_cast<std::size_t>(missing), pixels, _width)) {
            reject(1);
            return false;
          }
          _row_times[static_cast<std::size_t>(missing)] = result.source_time_seconds;
        }
        _next_row = static_cast<int>(result.picture_row);
        if (_diagnostics_enabled) {
          _diagnostics.accepted_rows += static_cast<uint64_t>(_next_row);
          _diagnostics.filled_rows += static_cast<uint64_t>(_next_row);
          _diagnostics.active_rows = _next_row;
        }
      }
      if (_diagnostics_enabled) _diagnostics.waiting_for_row_zero = false;
    }

    if (result.picture_row < _next_row) {
      // A late/duplicate callback is not allowed to overwrite a row already selected.
      // Ignore it without aborting the current field; the next in-order row can continue.
      if (_diagnostics_enabled) {
        ++_diagnostics.rejected_rows;
        ++_diagnostics.row_order_rejections;
        _diagnostics.last_gap_expected = _next_row;
        _diagnostics.last_gap_received = result.picture_row;
        _diagnostics.last_gap_previous_output = static_cast<int>(_last_output);
        _diagnostics.last_gap_current_output = static_cast<int>(result.output);
        _diagnostics.last_reject = 3;
      }
      return false;
    }
    if (result.picture_row > _next_row) {
      // Only forward gaps within the current field identity can be reconstructed.
      if (result.picture_row - _next_row > _max_gap_rows || _next_row == 0) {
        reject(3, _next_row, result.picture_row, result.output);
        return false;
      }
      const int gap = static_cast<int>(result.picture_row - _next_row);
      if (_diagnostics_enabled) {
        if (gap == 1) ++_diagnostics.gap_1;
        else if (gap == 2) ++_diagnostics.gap_2;
        else if (gap <= 5) ++_diagnostics.gap_3_5;
        else ++_diagnostics.gap_6_plus;
      }
      if (_diagnostics_enabled) _diagnostics.last_gap_expected = _next_row;
      if (_diagnostics_enabled) _diagnostics.last_gap_received = result.picture_row;
      if (_diagnostics_enabled) _diagnostics.last_gap_previous_output = static_cast<int>(_last_output);
      if (_diagnostics_enabled) _diagnostics.last_gap_current_output = static_cast<int>(result.output);

      const double previous_time = _row_times[static_cast<std::size_t>(_next_row - 1)];
      for (int missing = 0; missing < gap; ++missing) {
        const int row_index = _next_row + missing;
        if (!copy_field_row(static_cast<std::size_t>(_next_row - 1),
                            static_cast<std::size_t>(row_index), _width)) {
          reject(1);
          return false;
        }
        const double t1 = result.source_time_seconds;
        _row_times[static_cast<std::size_t>(row_index)] =
            t1 >= previous_time
                ? previous_time + (t1 - previous_time) * static_cast<double>(missing + 1) /
                                      static_cast<double>(gap + 1)
                : previous_time;
        ++_next_row;
        if (_diagnostics_enabled) ++_diagnostics.accepted_rows;
        if (_diagnostics_enabled) ++_diagnostics.filled_rows;
      }
      if (_diagnostics_enabled) _diagnostics.active_rows = _next_row;
    }

    // A/B fallback can switch between independent callback streams. Their host-arrival
    // timestamps are individually monotonic but are not guaranteed to be monotonic when
    // interleaved. Preserve valid video rows; once timing reverses, mark this whole field's
    // LineTimes unknown so downstream latency diagnostics fail closed instead of dropping
    // otherwise displayable video.
    if (_next_row > 0 && result.source_time_seconds < _last_source_time)
      _timing_valid = false;

    const std::size_t row = static_cast<std::size_t>(result.picture_row);
    if (!copy_input_row(row, pixels, _width)) {
      reject(1);
      return false;
    }
    _row_times[row] = result.source_time_seconds;
    _last_source_time = result.source_time_seconds;
    ++_next_row;
    if (_diagnostics_enabled) ++_diagnostics.accepted_rows;
    _last_output = result.output;
    if (_diagnostics_enabled) _diagnostics.active_rows = _next_row;

    const bool final_row = _next_row == field_rows;
    // The upper (even-line) smooth field cannot publish its newest interpolated line until
    // the following field row is available. This is the same y1 rule as FrontEnd::row_drawn.
    const int y1 = final_row ? _height :
        (_smooth_lines && _field_parity == 1 ? 2 * _next_row - 1 : 2 * _next_row);

    if (_strips && (y1 - _part_y >= 2 * kStripRows || final_row)) {
      if (!render_lines(_part_y, y1, field_rows)) { reject(1); return false; }
      Frame frame{reinterpret_cast<const uint8_t *>(_pixels.data()), _width, _height, _part_y, y1,
                  line_times(_part_y, y1, field_rows)};
      frame.field_sequence = _output_field_sequence;
      frame.field_parity = _field_parity;
      frame.input_stream_generation = _input_generation;
      frame.decoder_instance_generation = _output_generation;
      frame.identity_valid = true;
      sink(frame);
      if (_diagnostics_enabled) ++_diagnostics.published_batches;
      _part_y = y1;
    }

    if (final_row) {
      if (!_strips) {
        if (!render_lines(0, _height, field_rows)) { reject(1); return false; }
        Frame frame{reinterpret_cast<const uint8_t *>(_pixels.data()), _width, _height, 0, _height,
                    line_times(0, _height, field_rows)};
        frame.field_sequence = _output_field_sequence;
        frame.field_parity = _field_parity;
        frame.input_stream_generation = _input_generation;
        frame.decoder_instance_generation = _output_generation;
        frame.identity_valid = true;
        sink(frame);
        if (_diagnostics_enabled) ++_diagnostics.published_batches;
      }
      if (_diagnostics_enabled) ++_diagnostics.completed_fields;
      _active = false;
      if (_diagnostics_enabled) _diagnostics.active_rows = 0;
    }
    return true;
  }


 public:
  void reset() noexcept {
    if (_active && _next_row > 0) {
      if (_diagnostics_enabled) ++_diagnostics.aborted_fields;
    }
    _require_row_zero = true;
    if (_diagnostics_enabled) _diagnostics.waiting_for_row_zero = true;
    _active = false;
    _next_row = 0;
    if (_diagnostics_enabled) _diagnostics.active_rows = 0;
    _part_y = 0;
    _last_source_time = 0;
    _field_start_time = 0;
    _field_start_time_valid = false;
    _field_sequence = 0;
    _decoder_generation = 0;
    _timing_valid = true;
  }
  int next_row() const noexcept { return _next_row; }
  const FusionAssemblerDiagnostics &diagnostics() const noexcept { return _diagnostics; }

 private:
  // The assembler is prepared once before the fusion worker starts. Treat any
  // unexpected capacity change as invalid input instead of forming an iterator
  // into storage that cannot hold a complete PAL field / line-doubled frame.
  bool field_row_range_valid(std::size_t row, std::size_t width) const noexcept {
    if (width == 0 || width > static_cast<std::size_t>(_max_width) || row >= 288u)
      return false;
    const std::size_t size = _field_pixels.size();
    if (row > size / width) return false;
    const std::size_t offset = row * width;
    return offset <= size && width <= size - offset;
  }

  bool copy_input_row(std::size_t row, std::span<const uint32_t> source,
                      int width) noexcept {
    if (width <= 0 || source.data() == nullptr ||
        source.size() < static_cast<std::size_t>(width) ||
        !field_row_range_valid(row, static_cast<std::size_t>(width)))
      return false;
    const std::size_t row_pixels = static_cast<std::size_t>(width);
    std::memcpy(_field_pixels.data() + row * row_pixels, source.data(),
                row_pixels * sizeof(uint32_t));
    return true;
  }

  bool copy_field_row(std::size_t source_row, std::size_t destination_row,
                      int width) noexcept {
    if (width <= 0 ||
        !field_row_range_valid(source_row, static_cast<std::size_t>(width)) ||
        !field_row_range_valid(destination_row, static_cast<std::size_t>(width)))
      return false;
    const std::size_t row_pixels = static_cast<std::size_t>(width);
    std::memcpy(_field_pixels.data() + destination_row * row_pixels,
                _field_pixels.data() + source_row * row_pixels,
                row_pixels * sizeof(uint32_t));
    return true;
  }

  bool buffers_ready() const noexcept {
    if (!_prepared || _max_width <= 0 || _max_width > kFusionLineMaxWidth) return false;
    const std::size_t width = static_cast<std::size_t>(_max_width);
    return _field_pixels.size() >= width * 288u &&
           _pixels.size() >= width * 576u;
  }

  void reject(int reason, int64_t expected = -1, int64_t received = -1,
              FusionRuntimeOutput current_output = FusionRuntimeOutput::None) noexcept {
    if (_active && _next_row > 0) if (_diagnostics_enabled) ++_diagnostics.aborted_fields;
    _active = false;
    _next_row = 0;
    _part_y = 0;
    if (_diagnostics_enabled) ++_diagnostics.rejected_rows;
    if (_diagnostics_enabled && reason == 1) ++_diagnostics.invalid_rows;
    else if (_diagnostics_enabled && reason == 2) ++_diagnostics.field_start_rejections;
    else if (_diagnostics_enabled && reason == 3) {
      if (_diagnostics_enabled) ++_diagnostics.row_order_rejections;
      if (_diagnostics_enabled) _diagnostics.last_gap_expected = expected;
      if (_diagnostics_enabled) _diagnostics.last_gap_received = received;
      if (_diagnostics_enabled) _diagnostics.last_gap_previous_output = static_cast<int>(_last_output);
      if (_diagnostics_enabled) _diagnostics.last_gap_current_output = static_cast<int>(current_output);
      const int64_t gap = received - expected;
      if (_diagnostics_enabled) {
        if (gap == 1) ++_diagnostics.gap_1;
        else if (gap == 2) ++_diagnostics.gap_2;
        else if (gap >= 3 && gap <= 5) ++_diagnostics.gap_3_5;
        else if (gap > 5) ++_diagnostics.gap_6_plus;
      }
    }
    _require_row_zero = true;
    if (_diagnostics_enabled) _diagnostics.waiting_for_row_zero = true;
    if (_diagnostics_enabled) _diagnostics.last_reject = reason;
    if (_diagnostics_enabled) _diagnostics.active_rows = _next_row;
  }
  bool render_lines(int y0, int y1, int field_rows) noexcept {
    // Keep all row addressing within the preallocated PAL-sized backing stores.
    // These checks are intentionally allocation-free on the fusion hot path.
    if (!buffers_ready() || _width <= 0 || _width > _max_width ||
        field_rows <= 0 || field_rows > 288 || y0 < 0 || y1 < y0 ||
        y1 > 2 * field_rows || _height != 2 * field_rows ||
        _pixels.size() < static_cast<std::size_t>(_width) *
                             static_cast<std::size_t>(_height)) return false;
    const auto *field = reinterpret_cast<const uint8_t *>(_field_pixels.data());
    auto *frame = reinterpret_cast<uint8_t *>(_pixels.data());
    if (_smooth_lines)
      _deinterlacer.smooth(field, _field_parity == 1, _width, field_rows, frame, y0, y1);
    else
      double_lines(field, _width, field_rows, frame, y0, y1);
    return true;
  }

  LineTimes line_times(int y0, int y1, int field_rows) const noexcept {
    if (!_timing_valid) return {};
    const int first = std::clamp(y0 / 2, 0, field_rows - 1);
    const int last = std::clamp((y1 - 1) / 2, 0, field_rows - 1);
    return LineTimes{_row_times[static_cast<std::size_t>(first)],
                     _row_times[static_cast<std::size_t>(last)]};
  }

  std::vector<uint32_t> _field_pixels;  // PAL field rows, allocated in prepare()
  std::vector<uint32_t> _pixels;        // complete line-doubled output frame
  Deinterlacer _deinterlacer;            // scratch capacity is warmed in prepare()
  std::array<double, 288> _row_times{};
  int _max_width = 0, _width = 0, _height = 0, _next_row = 0, _part_y = 0, _field_parity = -1;
  bool _prepared = false;
  bool _pal = false, _active = false, _strips = true, _smooth_lines = false;
  bool _timing_valid = true, _require_row_zero = false;
  double _last_source_time = 0, _field_start_time = 0;
  uint64_t _field_sequence = 0, _decoder_generation = 0;
  uint64_t _input_generation = 0, _output_field_sequence = 0, _output_generation = 0;
  bool _field_start_time_valid = false;
  int _max_gap_rows = 3;
  FusionRuntimeOutput _last_output = FusionRuntimeOutput::None;
  FusionAssemblerDiagnostics _diagnostics{};
  bool _diagnostics_enabled = true;
};

}  // namespace kp::fusion
