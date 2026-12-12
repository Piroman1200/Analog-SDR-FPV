#include "optical_sequence.h"

namespace kp {
OpticalTransitionSequence::OpticalTransitionSequence() : OpticalTransitionSequence(Config{}) {}

OpticalTransitionSequence::OpticalTransitionSequence(Config config) : _cfg(config), _state(config.seed) {
  const uint32_t rate_floor_ms = config.max_transition_rate_hz
      ? (1000u + config.max_transition_rate_hz - 1u) / config.max_transition_rate_hz : 0u;
  _valid = config.seed != 0 && config.min_hold_ms > 0 &&
           config.max_hold_ms >= config.min_hold_ms && config.max_transition_rate_hz > 0 &&
           config.min_hold_ms >= rate_floor_ms;
}

void OpticalTransitionSequence::reset(uint32_t seed) {
  _state = seed;
  _index = 0;
  _white = false;
  const uint32_t rate_floor_ms = _cfg.max_transition_rate_hz
      ? (1000u + _cfg.max_transition_rate_hz - 1u) / _cfg.max_transition_rate_hz : 0u;
  _valid = _cfg.min_hold_ms > 0 && _cfg.max_hold_ms >= _cfg.min_hold_ms &&
           _cfg.max_transition_rate_hz > 0 && _cfg.min_hold_ms >= rate_floor_ms && seed != 0;
}

uint32_t OpticalTransitionSequence::random() {
  // xorshift32: deterministic across platforms; zero is excluded by constructor/reset.
  uint32_t x = _state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  _state = x;
  return x;
}

OpticalSequenceStep OpticalTransitionSequence::next() {
  if (!_valid) return {};
  // Jittered holds avoid locking transitions to a 50/60 Hz display refresh cadence.
  const uint32_t span = static_cast<uint32_t>(_cfg.max_hold_ms - _cfg.min_hold_ms) + 1u;
  const uint16_t hold = static_cast<uint16_t>(_cfg.min_hold_ms + random() % span);
  const bool next_white = (random() & 1u) != 0;
  const bool changed = next_white != _white;
  _white = next_white;
  return {_index++, _white, changed, hold};
}
}  // namespace kp
