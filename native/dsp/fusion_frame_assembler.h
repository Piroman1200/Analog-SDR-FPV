// FUS-008: assemble selected completed field rows into the existing FrameSink contract.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <vector>

#include "fusion_line_runtime.h"
#include "video.h"

namespace kp::fusion {

// Converts selected/fused decoder rows into the line-doubled field-strip contract emitted
// by FrontEnd. Match its kStripRows batching so the render thread is not woken once per
// decoded line. A/B decoder generations and field_sequence counters are source-local, so
// they must not be used as output-field identity when fallback switches between A and B.
class FusionFieldAssembler {
 public:
  // Allocate the maximum PAL field buffer before the live row callback starts.
  // push() is then allocation-free and remains bounded for every supported width.
  void prepare() { _pixels.resize(static_cast<std::size_t>(kFusionLineMaxWidth) * 576u); }

  bool push(const FusionRuntimeResult &result, const uint32_t *pixels,
            const FrameSink &sink, bool strips = true) noexcept {
    if (result.output == FusionRuntimeOutput::None || !pixels || !sink ||
        result.width <= 0 || result.width > kFusionLineMaxWidth ||
        result.field_parity < 0 || result.field_parity > 1 ||
        result.picture_row < 0 || !std::isfinite(result.source_time_seconds)) return false;

    const int height = result.pal ? 576 : 484;
    const int field_rows = height / 2;
    if (result.picture_row >= field_rows) return false;

    // A row-zero callback starts the next output field. Decoder-local field_sequence and
    // decoder_generation values can change on an A/B fallback switch even for the same
    // logical field, so only shared stream generation and decoded field coordinates matter.
    const bool row_zero_boundary = _active && _next_row > 0 && result.picture_row == 0;
    const bool new_field = !_active || row_zero_boundary || result.pal != _pal ||
        result.field_parity != _field_parity ||
        result.input_generation != _input_generation ||
        result.width != _width;

    if (new_field) {
      // A new field may begin only at row zero. This also prevents a source switch or
      // generation change halfway through a field from mixing old and new rows.
      if (result.picture_row != 0) {
        _active = false;
        _next_row = 0;
        _strip_start_row = 0;
        return false;
      }
      _width = result.width;
      _height = height;
      _pal = result.pal;
      _field_parity = result.field_parity;
      _input_generation = result.input_generation;
      _next_row = 0;
      _strip_start_row = 0;
      _strips = strips;
      _first_time = result.source_time_seconds;
      _strip_first_time = result.source_time_seconds;
      _last_time = result.source_time_seconds;
      _active = true;
      const std::size_t count = static_cast<std::size_t>(_width) * _height;
      if (_pixels.size() < count) {
        _active = false;
        return false;
      }
      std::fill_n(_pixels.begin(), count, 0u);
    }

    if (result.picture_row != _next_row) {
      // A missing or duplicate row invalidates this field. Do not patch over it with a
      // later row; wait for a clean row-zero boundary.
      _active = false;
      _next_row = 0;
      _strip_start_row = 0;
      return false;
    }

    if (_next_row == _strip_start_row) _strip_first_time = result.source_time_seconds;
    const std::size_t row = static_cast<std::size_t>(result.picture_row) * 2u;
    const std::size_t stride = static_cast<std::size_t>(_width);
    std::copy_n(pixels, _width, _pixels.begin() + row * stride);
    std::copy_n(pixels, _width, _pixels.begin() + (row + 1u) * stride);

    _last_time = result.source_time_seconds;
    ++_next_row;
    if (_strips && (_next_row - _strip_start_row >= kStripRows || _next_row == field_rows)) {
      const int y0 = _strip_start_row * 2;
      const int y1 = _next_row * 2;
      Frame frame{reinterpret_cast<const uint8_t *>(_pixels.data()), _width, _height, y0, y1,
                  LineTimes{_strip_first_time, _last_time}};
      sink(frame);
      _strip_start_row = _next_row;
    }

    if (_next_row == field_rows) {
      if (!_strips) {
        Frame frame{reinterpret_cast<const uint8_t *>(_pixels.data()), _width, _height, 0, _height,
                    LineTimes{_first_time, _last_time}};
        sink(frame);
      }
      _active = false;
    }
    return true;
  }

  void reset() noexcept {
    _active = false;
    _next_row = 0;
    _strip_start_row = 0;
  }
  int next_row() const noexcept { return _next_row; }

 private:
  std::vector<uint32_t> _pixels;  // grows only on prepare(), never in the row hot path
  int _width = 0, _height = 0, _next_row = 0, _strip_start_row = 0, _field_parity = -1;
  bool _pal = false, _active = false, _strips = true;
  double _first_time = 0, _strip_first_time = 0, _last_time = 0;
  uint64_t _input_generation = 0;
};

}  // namespace kp::fusion
