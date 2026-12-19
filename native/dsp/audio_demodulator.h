// Optional FM sound-subcarrier receiver for the analog FPV discriminator stream.
// The input is the wideband RF FM discriminator output at 20 MS/s, before video-only decoding filters.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace kp {

class AudioPcmQueue {
 public:
  static constexpr std::size_t kCapacity = 16384;  // 341 ms at 48 kHz; fixed storage.

  // Single producer (audio worker), single consumer (Android AudioTrack thread).
  void push(std::span<const int16_t> samples, uint64_t epoch, uint64_t source_epoch) noexcept {
    uint32_t head = _head.load(std::memory_order_relaxed);
    const uint32_t tail = _tail.load(std::memory_order_acquire);
    const uint32_t used = head - tail;
    const std::size_t free = used >= kCapacity ? 0 : kCapacity - used;
    const std::size_t count = std::min(samples.size(), free);
    for (std::size_t i = 0; i < count; ++i)
      _samples[(head + static_cast<uint32_t>(i)) % kCapacity] = Sample{samples[i], epoch, source_epoch};
    _head.store(head + static_cast<uint32_t>(count), std::memory_order_release);
    if (count != samples.size()) _dropped.fetch_add(samples.size() - count, std::memory_order_relaxed);
  }

  // Old watch generations are drained but never played after a mode/configuration change.
  std::size_t read(std::span<int16_t> output, uint64_t expected_epoch, uint64_t expected_source_epoch) noexcept {
    uint32_t tail = _tail.load(std::memory_order_relaxed);
    const uint32_t head = _head.load(std::memory_order_acquire);
    std::size_t written = 0;
    while (tail != head && written < output.size()) {
      const Sample sample = _samples[tail % kCapacity];
      if (sample.epoch == expected_epoch && sample.source_epoch == expected_source_epoch)
        output[written++] = sample.value;
      ++tail;
    }
    _tail.store(tail, std::memory_order_release);
    return written;
  }

  uint64_t dropped_samples() const noexcept { return _dropped.load(std::memory_order_relaxed); }
  std::size_t size() const noexcept {
    return _head.load(std::memory_order_acquire) - _tail.load(std::memory_order_acquire);
  }

 private:
  struct Sample {
    int16_t value = 0;
    uint64_t epoch = 0;
    uint64_t source_epoch = 0;
  };
  std::array<Sample, kCapacity> _samples{};
  alignas(64) std::atomic<uint32_t> _head{0};
  alignas(64) std::atomic<uint32_t> _tail{0};
  std::atomic<uint64_t> _dropped{0};
};


struct AudioDemodBlock {
  std::vector<float> samples;
  uint64_t audio_epoch = 0;
  uint64_t source_epoch = 0;
  int source = 0;
  bool fusion = false;
};

// One SPSC queue per decoder lane. Moving the existing demod buffer avoids a second 20 MS/s copy.
class AudioDemodBlockQueue {
 public:
  static constexpr std::size_t kCapacity = 8;

  bool push(std::vector<float> &samples, uint64_t audio_epoch,
            uint64_t source_epoch, int source, bool fusion) noexcept {
    const uint32_t head = _head.load(std::memory_order_relaxed);
    const uint32_t tail = _tail.load(std::memory_order_acquire);
    if (head - tail >= kCapacity) {
      _dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    auto &slot = _blocks[head % kCapacity];
    slot.samples = std::move(samples);
    slot.audio_epoch = audio_epoch;
    slot.source_epoch = source_epoch;
    slot.source = source;
    slot.fusion = fusion;
    _head.store(head + 1, std::memory_order_release);
    return true;
  }

  // The Fusion selector is a publication policy, not a global audio-source gate.
  // Legacy Off/Best/Combine audio always comes from the already selected A/combined stream.
  static bool accepts_pcm(bool fusion, int source, int selected,
                          uint64_t block_source_epoch, uint64_t current_source_epoch) noexcept {
    return block_source_epoch == current_source_epoch && (!fusion || source == selected);
  }

  uint64_t dropped_blocks() const noexcept { return _dropped.load(std::memory_order_relaxed); }
  std::size_t size() const noexcept {
    return _head.load(std::memory_order_acquire) - _tail.load(std::memory_order_acquire);
  }

  bool pop(AudioDemodBlock &output) noexcept {
    const uint32_t tail = _tail.load(std::memory_order_relaxed);
    const uint32_t head = _head.load(std::memory_order_acquire);
    if (tail == head) return false;
    auto &slot = _blocks[tail % kCapacity];
    output.samples = std::move(slot.samples);
    output.audio_epoch = slot.audio_epoch;
    output.source_epoch = slot.source_epoch;
    output.source = slot.source;
    output.fusion = slot.fusion;
    _tail.store(tail + 1, std::memory_order_release);
    return true;
  }

 private:
  std::array<AudioDemodBlock, kCapacity> _blocks{};
  alignas(64) std::atomic<uint32_t> _head{0};
  alignas(64) std::atomic<uint32_t> _tail{0};
  std::atomic<uint64_t> _dropped{0};
};

class AudioDemodulator {
 public:
  static constexpr double kInputRate = 20'000'000.0;
  static constexpr std::size_t kDecimation = 32;
  static constexpr double kIntermediateRate = kInputRate / kDecimation;
  static constexpr double kOutputRate = 48'000.0;
  static constexpr double kDefaultSubcarrierHz = 6'500'000.0;
  static constexpr double kDefaultDeviationHz = 75'000.0;

  AudioDemodulator() noexcept { reset(kDefaultSubcarrierHz); }

  void reset(double subcarrier_hz = kDefaultSubcarrierHz) noexcept {
    _subcarrier_hz = std::clamp(subcarrier_hz, 4'500'000.0, 9'000'000.0);
    const double omega = 2.0 * kPi * _subcarrier_hz / kInputRate;
    _oscillator_step = {std::cos(omega), -std::sin(omega)};
    _oscillator = {1.0, 0.0};
    _oscillator_samples = 0;
    configure_subcarrier_filter();
    _audio_lowpass_a.configure(18'000.0, kIntermediateRate, 0.541196100146197);
    _audio_lowpass_b.configure(18'000.0, kIntermediateRate, 1.306562964876377);
    _previous_carrier = {};
    _have_previous_carrier = false;
    _decimation_phase = 0;
    _audio_index = 0;
    _previous_audio = 0.0;
    _next_output_time = 1.0;
    _dc_estimate = 0.0;
    _dc_alpha = 1.0 - std::exp(-2.0 * kPi * 20.0 / kIntermediateRate);
    _deemphasis = 0.0;
    _gate_sum = _gate_square_sum = 0.0;
    _gate_count = 0;
    _gate_open = false;
    _gate_gain = 0.0;
  }

  void set_deviation_hz(double deviation_hz) noexcept {
    const double value = std::clamp(deviation_hz, 25'000.0, 100'000.0);
    if (std::abs(value - _deviation_hz) < 1.0) return;
    _deviation_hz = value;
    configure_subcarrier_filter();
  }

  void set_deemphasis_us(double microseconds) noexcept {
    const double value = std::clamp(microseconds, 0.0, 100.0);
    _deemphasis_tau_seconds = value * 1e-6;
    _deemphasis_alpha = value > 0.0
        ? std::exp(-1.0 / (kOutputRate * _deemphasis_tau_seconds)) : 0.0;
  }

  // No allocations. Output is signed 16-bit mono PCM at 48 kHz.
  std::size_t process(std::span<const float> discriminator_mhz,
                      std::span<int16_t> output) noexcept {
    std::size_t written = 0;
    for (const float sample_mhz : discriminator_mhz) {
      const std::complex<double> mixed(
          static_cast<double>(sample_mhz) * _oscillator.real(),
          static_cast<double>(sample_mhz) * _oscillator.imag());
      _oscillator *= _oscillator_step;
      if (++_oscillator_samples == 4096) {
        const double magnitude = std::abs(_oscillator);
        if (magnitude > 0.0) _oscillator /= magnitude;
        _oscillator_samples = 0;
      }

      const std::complex<double> filtered = _second_lowpass.process(_first_lowpass.process(mixed));
      if (++_decimation_phase != kDecimation) continue;
      _decimation_phase = 0;

      const double envelope = std::abs(filtered);
      _gate_sum += envelope;
      _gate_square_sum += envelope * envelope;
      ++_gate_count;
      if (_gate_count >= kGateWindowSamples) update_gate();

      double audio = 0.0;
      if (_have_previous_carrier) {
        const std::complex<double> product = filtered * std::conj(_previous_carrier);
        const double phase = std::atan2(product.imag(), product.real());
        const double frequency_hz = phase * kIntermediateRate / (2.0 * kPi);
        audio = frequency_hz / _deviation_hz;
      } else {
        _have_previous_carrier = true;
      }
      _previous_carrier = filtered;

      // Remove residual subcarrier tuning error (the VTX oscillator need not be exactly on nominal).
      _dc_estimate += _dc_alpha * (audio - _dc_estimate);
      audio -= _dc_estimate;
      audio = _audio_lowpass_b.process(_audio_lowpass_a.process(audio));

      const uint64_t current_index = _audio_index++;
      if (current_index > 0 && _next_output_time <= static_cast<double>(current_index)) {
        const double fraction = std::clamp(_next_output_time - static_cast<double>(current_index - 1), 0.0, 1.0);
        const double interpolated = _previous_audio + (audio - _previous_audio) * fraction;
        _next_output_time += kIntermediateRate / kOutputRate;
        _deemphasis = _deemphasis_tau_seconds > 0.0
            ? _deemphasis_alpha * _deemphasis + (1.0 - _deemphasis_alpha) * interpolated
            : interpolated;
        const double target = _gate_open ? 1.0 : 0.0;
        _gate_gain += std::clamp(target - _gate_gain, -1.0 / 240.0, 1.0 / 240.0);
        const double scaled = std::clamp(_deemphasis * _gate_gain, -0.98, 0.98);
        if (written < output.size())
          output[written++] = static_cast<int16_t>(std::lrint(scaled * 32767.0));
      }
      _previous_audio = audio;
    }
    return written;
  }

 private:
  static constexpr double kPi = 3.1415926535897932384626433832795;
  static constexpr uint32_t kGateWindowSamples = 6250;  // 10 ms at 625 kHz.

  struct Biquad {
    double b0 = 0, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::complex<double> z1{}, z2{};

    void configure(double cutoff_hz, double sample_rate, double q) noexcept {
      const double w0 = 2.0 * kPi * cutoff_hz / sample_rate;
      const double c = std::cos(w0), s = std::sin(w0);
      const double alpha = s / (2.0 * q);
      const double a0 = 1.0 + alpha;
      b0 = (1.0 - c) * 0.5 / a0;
      b1 = (1.0 - c) / a0;
      b2 = b0;
      a1 = -2.0 * c / a0;
      a2 = (1.0 - alpha) / a0;
      z1 = z2 = {};
    }

    std::complex<double> process(std::complex<double> x) noexcept {
      const std::complex<double> y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }

    double process(double x) noexcept {
      const double y = b0 * x + z1.real();
      z1 = {b1 * x - a1 * y + z2.real(), 0.0};
      z2 = {b2 * x - a2 * y, 0.0};
      return y;
    }
  };

  void configure_subcarrier_filter() noexcept {
    // The subcarrier FM spectrum is approximately deviation + highest audio frequency on each side.
    // Keep margin for the FM sidebands before the fixed /32 decimator.
    const double cutoff = std::clamp(_deviation_hz * 1.3 + 30'000.0, 120'000.0, 160'000.0);
    _first_lowpass.configure(cutoff, kInputRate, 0.541196100146197);
    _second_lowpass.configure(cutoff, kInputRate, 1.306562964876377);
  }

  void update_gate() noexcept {
    const double mean = _gate_sum / static_cast<double>(_gate_count);
    const double variance = std::max(0.0, _gate_square_sum / static_cast<double>(_gate_count) - mean * mean);
    const double coefficient_of_variation = mean > 1e-12 ? std::sqrt(variance) / mean : 1.0;
    // A real sound subcarrier is a narrow, nearly constant-envelope FM carrier. Broadband video/noise is not.
    _gate_open = mean >= 0.003 && coefficient_of_variation < (_gate_open ? 0.48 : 0.40);
    _gate_sum = _gate_square_sum = 0.0;
    _gate_count = 0;
  }

  double _subcarrier_hz = kDefaultSubcarrierHz;
  double _deviation_hz = kDefaultDeviationHz;
  double _deemphasis_tau_seconds = 75e-6, _deemphasis_alpha = std::exp(-1.0 / (kOutputRate * 75e-6));
  std::complex<double> _oscillator{1.0, 0.0}, _oscillator_step{1.0, 0.0};
  uint32_t _oscillator_samples = 0, _decimation_phase = 0;
  Biquad _first_lowpass{}, _second_lowpass{}, _audio_lowpass_a{}, _audio_lowpass_b{};
  std::complex<double> _previous_carrier{};
  bool _have_previous_carrier = false;
  uint64_t _audio_index = 0;
  double _previous_audio = 0.0, _next_output_time = 1.0;
  double _dc_estimate = 0.0, _dc_alpha = 0.0, _deemphasis = 0.0;
  double _gate_sum = 0.0, _gate_square_sum = 0.0;
  uint32_t _gate_count = 0;
  bool _gate_open = false;
  double _gate_gain = 0.0;
};

}  // namespace kp
