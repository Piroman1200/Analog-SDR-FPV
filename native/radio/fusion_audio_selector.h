#pragma once
#include <algorithm>
#include <cstdint>
namespace kp {
class FusionAudioSelector {
 public:
  static constexpr int64_t kConfirmMs = 350;
  static constexpr int64_t kMinimumDwellMs = 500;
  explicit FusionAudioSelector(int initial = 0) noexcept : _selected(initial == 0 ? 0 : 1) {}
  void reset(int selected, int64_t now_ms = 0) noexcept {
    _selected = selected == 0 ? 0 : 1; _candidate = -1; _candidate_since_ms = 0; _last_switch_ms = now_ms;
  }
  int update_single(int source, int64_t now_ms) noexcept {
    const int next = source == 0 ? 0 : 1;
    if (next != _selected) { _selected = next; _last_switch_ms = now_ms; }
    _candidate = -1; return _selected;
  }
  int update_fused(int64_t now_ms, uint64_t a_pixels, uint64_t b_pixels) noexcept {
    if (a_pixels == b_pixels || (a_pixels == 0 && b_pixels == 0)) { _candidate = -1; return _selected; }
    const uint64_t selected_pixels = _selected == 0 ? a_pixels : b_pixels;
    const uint64_t other_pixels = _selected == 0 ? b_pixels : a_pixels;
    if (other_pixels <= selected_pixels ||
        other_pixels - selected_pixels < std::max<uint64_t>(1, selected_pixels / 20)) {
      _candidate = -1; return _selected;
    }
    const int challenger = 1 - _selected;
    if (_candidate != challenger) { _candidate = challenger; _candidate_since_ms = now_ms; return _selected; }
    if (now_ms - _candidate_since_ms < kConfirmMs ||
        (_last_switch_ms != 0 && now_ms - _last_switch_ms < kMinimumDwellMs)) return _selected;
    _selected = challenger; _last_switch_ms = now_ms; _candidate = -1; return _selected;
  }
 private:
  int _selected = 0, _candidate = -1;
  int64_t _candidate_since_ms = 0, _last_switch_ms = 0;
};
}  // namespace kp
