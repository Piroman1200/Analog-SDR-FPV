#include "frame_gate.h"

namespace kp {

void FrameGate::frame(const Frame &f) {
  std::lock_guard<std::mutex> lock(_mutex);
  if (_left > 0) {  // in a picture that is hidden: counted once it has finished
    if (f.finished()) {
      --_left;
      if (_diagnostics_enabled.load(std::memory_order_relaxed)) _hidden.fetch_add(1, std::memory_order_relaxed);
    }
    return;
  }
  _out(f);
  // With strip delivery, several callbacks make one picture. Count only its final strip,
  // matching hidden() which counts completed pictures rather than strip callbacks.
  if (f.finished() && _diagnostics_enabled.load(std::memory_order_relaxed))
    _forwarded.fetch_add(1, std::memory_order_relaxed);
}

void FrameGate::gap(int64_t now_ms) {
  if (!_on) return;
  std::lock_guard<std::mutex> lock(_mutex);
  if (!_on || now_ms - _last_ms < kEveryMs) return;
  _last_ms = now_ms;
  _left = kFrames;
}

void FrameGate::reset() {
  std::lock_guard<std::mutex> lock(_mutex);
  _left = 0;
  _last_ms = std::numeric_limits<int64_t>::min() / 2;
  _hidden = 0;
  _forwarded = 0;
}

}  // namespace kp
