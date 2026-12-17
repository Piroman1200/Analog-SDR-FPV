#include "frame_gate.h"

namespace kp {

void FrameGate::frame(const Frame &f) {
  if (_left.load(std::memory_order_relaxed) > 0) {  // in a picture that is hidden: counted once it has finished
    if (f.finished()) {
      _left--;
      _hidden++;
    }
    return;
  }
  _out(f);
  // With strip delivery, several callbacks make one picture. Count only its final strip,
  // matching hidden() which counts completed pictures rather than strip callbacks.
  if (f.finished()) _forwarded.fetch_add(1, std::memory_order_relaxed);
}

void FrameGate::gap(int64_t now_ms) {
  if (!_on) return;
  int64_t last = _last_ms.load(std::memory_order_relaxed);
  for (;;) {
    if (now_ms - last < kEveryMs) return;
    if (_last_ms.compare_exchange_weak(last, now_ms, std::memory_order_relaxed,
                                       std::memory_order_relaxed)) break;
  }
  _left = kFrames;
}

void FrameGate::reset() {
  _left = 0;
  _hidden = 0;
  _forwarded = 0;
}

}  // namespace kp
