#include "audio_demodulator.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kFs = kp::AudioDemodulator::kInputRate;

bool check(bool ok, const char *what) {
  if (!ok) std::fprintf(stderr, "FAIL: %s\n", what);
  return ok;
}

std::vector<int16_t> decode(std::span<const float> input, double carrier_hz) {
  kp::AudioDemodulator decoder;
  decoder.reset(kp::AudioDemodulator::kDefaultSubcarrierHz);
  std::vector<int16_t> pcm;
  std::array<int16_t, 256> block{};
  for (std::size_t at = 0; at < input.size();) {
    const std::size_t count = std::min<std::size_t>(32768, input.size() - at);
    const std::size_t n = decoder.process(input.subspan(at, count), block);
    pcm.insert(pcm.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n));
    at += count;
  }
  (void)carrier_hz;
  return pcm;
}

bool recovers_audio_tone_with_subcarrier_frequency_error() {
  constexpr std::size_t count = 1'000'000;  // 50 ms, 2,400 PCM samples
  constexpr double audio_hz = 1000.0;
  constexpr double modulation = 0.25;
  constexpr double deviation_hz = kp::AudioDemodulator::kDefaultDeviationHz;
  std::vector<float> input(count);
  double phase = 0.0;
  for (std::size_t i = 0; i < count; ++i) {
    const double t = static_cast<double>(i) / kFs;
    const double instantaneous = 6'505'000.0 + deviation_hz * modulation * std::sin(2.0 * kPi * audio_hz * t);
    phase = std::remainder(phase + 2.0 * kPi * instantaneous / kFs, 2.0 * kPi);
    input[i] = static_cast<float>(0.25 * std::cos(phase));
  }

  kp::AudioDemodulator decoder;
  decoder.reset(6'500'000.0);  // 5 kHz carrier error is within the intended tuning tolerance.
  std::vector<int16_t> pcm;
  std::array<int16_t, 256> block{};
  for (std::size_t at = 0; at < input.size();) {
    const std::size_t n_input = std::min<std::size_t>(32768, input.size() - at);
    const std::size_t n = decoder.process(std::span<const float>(input).subspan(at, n_input), block);
    pcm.insert(pcm.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n));
    at += n_input;
  }
  if (!check(pcm.size() >= 1800, "produce bounded-rate 48 kHz audio samples")) return false;

  // Ignore startup/filter/gate settling; measure the recovered 1 kHz component.
  double in_phase = 0.0, quadrature = 0.0;
  const std::size_t first = 1200;
  for (std::size_t i = first; i < pcm.size(); ++i) {
    const double angle = 2.0 * kPi * audio_hz * static_cast<double>(i) / 48000.0;
    const double sample = static_cast<double>(pcm[i]) / 32767.0;
    in_phase += sample * std::sin(angle);
    quadrature += sample * std::cos(angle);
  }
  const double amplitude = 2.0 * std::hypot(in_phase, quadrature) /
                          static_cast<double>(pcm.size() - first);
  return check(amplitude > 0.12 && amplitude < 0.42,
               "recover audio tone with correct scale despite subcarrier frequency offset");
}

bool rejects_noise_without_a_stable_sound_subcarrier() {
  constexpr std::size_t count = 1'000'000;
  std::vector<float> input(count);
  uint32_t state = 0x12345678u;
  for (float &sample : input) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    sample = (static_cast<float>(state & 0xffffu) / 32768.0f - 1.0f) * 0.01f;
  }
  const auto pcm = decode(input, 6'500'000.0);
  double square_sum = 0.0;
  for (std::size_t i = 1200; i < pcm.size(); ++i) {
    const double sample = static_cast<double>(pcm[i]) / 32767.0;
    square_sum += sample * sample;
  }
  const double rms = pcm.size() > 1200
      ? std::sqrt(square_sum / static_cast<double>(pcm.size() - 1200)) : 1.0;
  return check(rms < 0.02, "video/noise-only input remains effectively silent");
}

bool pcm_queue_discards_samples_from_previous_watch_generations() {
  kp::AudioPcmQueue queue;
  const std::array<int16_t, 3> old_samples{1, 2, 3};
  const std::array<int16_t, 2> new_samples{10, 20};
  queue.push(old_samples, 1, 4);
  queue.push(new_samples, 2, 5);
  std::array<int16_t, 4> output{};
  const std::size_t count = queue.read(output, 2, 5);
  return check(count == 2 && output[0] == 10 && output[1] == 20,
               "stale audio is drained, not replayed after a channel/configuration change");
}

bool pcm_queue_is_bounded_and_reports_overflow() {
  kp::AudioPcmQueue queue;
  std::array<int16_t, kp::AudioPcmQueue::kCapacity + 32> input{};
  queue.push(input, 7, 9);
  std::array<int16_t, kp::AudioPcmQueue::kCapacity> output{};
  const std::size_t read = queue.read(output, 7, 9);
  return check(read == kp::AudioPcmQueue::kCapacity &&
               queue.dropped_samples() == 32,
               "bounded PCM queue drops newest overflow and reports exact count");
}
}  // namespace

int main() {
  const bool a = recovers_audio_tone_with_subcarrier_frequency_error();
  const bool b = rejects_noise_without_a_stable_sound_subcarrier();
  const bool c = pcm_queue_is_bounded_and_reports_overflow();
  const bool d = pcm_queue_discards_samples_from_previous_watch_generations();
  std::printf("audio demod: %s\n", a && b && c && d ? "passed" : "failed");
  return a && b && c && d ? 0 : 1;
}
