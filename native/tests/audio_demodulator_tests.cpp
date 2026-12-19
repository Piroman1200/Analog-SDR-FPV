#include "audio_demodulator.h"
#include "channel_filter.h"
#include "fusion_audio_selector.h"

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

std::vector<int16_t> decode(std::span<const float> input) {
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

bool clips_over_deviation_without_pcm_wraparound() {
  constexpr std::size_t count = 1'000'000;
  constexpr double audio_hz = 1000.0;
  constexpr double modulation = 1.2;
  constexpr double deviation_hz = kp::AudioDemodulator::kDefaultDeviationHz;
  std::vector<float> input(count);
  double phase = 0.0;
  for (std::size_t i = 0; i < count; ++i) {
    const double t = static_cast<double>(i) / kFs;
    const double instantaneous = 6'500'000.0 + deviation_hz * modulation *
                                 std::sin(2.0 * kPi * audio_hz * t);
    phase = std::remainder(phase + 2.0 * kPi * instantaneous / kFs, 2.0 * kPi);
    input[i] = static_cast<float>(0.25 * std::cos(phase));
  }
  kp::AudioDemodulator decoder;
  std::vector<int16_t> pcm;
  std::array<int16_t, 256> block{};
  for (std::size_t at = 0; at < input.size();) {
    const std::size_t n_input = std::min<std::size_t>(32768, input.size() - at);
    const std::size_t n = decoder.process(std::span<const float>(input).subspan(at, n_input), block);
    pcm.insert(pcm.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n));
    at += n_input;
  }
  int maximum = 0;
  for (std::size_t i = 1200; i < pcm.size(); ++i)
    maximum = std::max(maximum, std::abs(static_cast<int>(pcm[i])));
  return check(maximum >= 32000 && maximum <= 32113,
               "over-deviation audio clips cleanly instead of wrapping signed PCM");
}

bool adaptive_channel_filter_preserves_the_configured_sound_subcarrier() {
  kp::ChannelFilter filter(20'000'000.0, true);
  const kp::ChannelFilter::Sync sync{false, 10.0f, 0.0f, 1.5f, 1.5f, 1.0f};
  filter.steer(sync, 0.1, 16.0f);  // 6.5 MHz subcarrier plus a 1.5 MHz guard band on either side.
  if (!check(filter.width() >= 16.0f, "widen active channel filter beyond the 6.5 MHz audio carrier")) return false;
  float taps[kp::ChannelFilter::kTaps]{};
  kp::ChannelFilter::taps(filter.width(), 20'000'000.0, taps);
  std::complex<double> response{};
  for (int i = 0; i < kp::ChannelFilter::kTaps; ++i) {
    const double phase = -2.0 * kPi * 6'500'000.0 * static_cast<double>(i) / 20'000'000.0;
    response += static_cast<double>(taps[i]) * std::complex<double>(std::cos(phase), std::sin(phase));
  }
  const double passband_db = 20.0 * std::log10(std::abs(response));
  if (!check(passband_db > -1.0, "keep the 6.5 MHz sound carrier within 1 dB of the channel-filter passband")) return false;
  filter.steer(sync, 0.1, 0.0f);
  return check(filter.width() == 9.0f,
               "restore the original video-only filter width when audio is disabled");
}

bool audio_input_queue_is_bounded_and_returns_moved_buffers() {
  kp::AudioDemodBlockQueue queue;
  for (int i = 0; i < static_cast<int>(kp::AudioDemodBlockQueue::kCapacity); ++i) {
    std::vector<float> samples(16, static_cast<float>(i + 1));
    if (!check(queue.push(samples, 4, 7, 0, true) && samples.empty(),
               "audio input queue takes ownership of a decoder buffer")) return false;
  }
  std::vector<float> overflow(16, 99.0f);
  if (!check(!queue.push(overflow, 4, 7, 0, true) && !overflow.empty() &&
             queue.dropped_blocks() == 1,
             "full audio input queue drops without stealing the decoder buffer")) return false;
  kp::AudioDemodBlock block;
  return check(queue.pop(block) && block.samples.size() == 16 &&
               block.samples.front() == 1.0f && block.audio_epoch == 4 &&
               block.source_epoch == 7,
               "audio worker receives the correct bounded decoder block");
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
  const auto pcm = decode(input);
  double square_sum = 0.0;
  for (std::size_t i = 1200; i < pcm.size(); ++i) {
    const double sample = static_cast<double>(pcm[i]) / 32767.0;
    square_sum += sample * sample;
  }
  const double rms = pcm.size() > 1200
      ? std::sqrt(square_sum / static_cast<double>(pcm.size() - 1200)) : 1.0;
  return check(rms < 0.02, "video/noise-only input remains effectively silent");
}

bool audio_gate_closes_when_a_detected_carrier_is_replaced_by_broadband_noise() {
  constexpr std::size_t segment = 500'000;  // 25 ms per segment.
  constexpr double audio_hz = 1000.0;
  constexpr double deviation_hz = kp::AudioDemodulator::kDefaultDeviationHz;
  std::vector<float> input(segment * 2);
  double phase = 0.0;
  for (std::size_t i = 0; i < segment; ++i) {
    const double t = static_cast<double>(i) / kFs;
    const double instantaneous = 6'500'000.0 + deviation_hz * 0.25 *
                                 std::sin(2.0 * kPi * audio_hz * t);
    phase = std::remainder(phase + 2.0 * kPi * instantaneous / kFs, 2.0 * kPi);
    input[i] = static_cast<float>(0.25 * std::cos(phase));
  }
  uint32_t state = 0x9e3779b9u;
  for (std::size_t i = segment; i < input.size(); ++i) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    input[i] = (static_cast<float>(state & 0xffffu) / 32768.0f - 1.0f) * 0.25f;
  }

  kp::AudioDemodulator decoder;
  std::vector<int16_t> pcm;
  std::array<int16_t, 256> block{};
  for (std::size_t at = 0; at < input.size();) {
    const std::size_t n_input = std::min<std::size_t>(32768, input.size() - at);
    const std::size_t n = decoder.process(std::span<const float>(input).subspan(at, n_input), block);
    pcm.insert(pcm.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n));
    at += n_input;
  }
  if (!check(pcm.size() >= 2200, "produce PCM across the carrier-to-noise transition")) return false;

  double carrier_square_sum = 0.0;
  for (std::size_t i = 400; i < 900; ++i) {
    const double sample = static_cast<double>(pcm[i]) / 32767.0;
    carrier_square_sum += sample * sample;
  }
  const double carrier_rms = std::sqrt(carrier_square_sum / 500.0);
  if (!check(carrier_rms > 0.08, "open the gate for a stable FM sound subcarrier")) return false;

  double noise_square_sum = 0.0;
  const std::size_t noise_start = pcm.size() - 480;
  for (std::size_t i = noise_start; i < pcm.size(); ++i) {
    const double sample = static_cast<double>(pcm[i]) / 32767.0;
    noise_square_sum += sample * sample;
  }
  const double noise_rms = std::sqrt(noise_square_sum / 480.0);
  return check(noise_rms < 0.02,
               "close the gate after the sound carrier disappears into strong broadband noise");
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
bool keeps_both_fusion_audio_demodulators_warm_across_source_switches() {
  constexpr std::size_t count = 1'000'000;
  constexpr double deviation_hz = kp::AudioDemodulator::kDefaultDeviationHz;
  auto make_signal = [&](double audio_hz, double carrier_hz) {
    std::vector<float> input(count);
    double phase = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
      const double t = static_cast<double>(i) / kFs;
      const double instantaneous = carrier_hz + deviation_hz * 0.25 *
          std::sin(2.0 * kPi * audio_hz * t);
      phase = std::remainder(phase + 2.0 * kPi * instantaneous / kFs, 2.0 * kPi);
      input[i] = static_cast<float>(0.25 * std::cos(phase));
    }
    return input;
  };
  const auto input_a = make_signal(900.0, 6'500'000.0);
  const auto input_b = make_signal(1400.0, 6'505'000.0);
  const auto reference_b = decode(input_b);

  kp::AudioDemodulator demod_a, demod_b;
  demod_a.reset(kp::AudioDemodulator::kDefaultSubcarrierHz);
  demod_b.reset(kp::AudioDemodulator::kDefaultSubcarrierHz);
  std::vector<int16_t> selected_b_after_switch;
  std::array<int16_t, 256> pcm_a{}, pcm_b{};
  std::size_t b_output_index = 0, switch_sample = 0;
  bool switched = false;
  constexpr std::size_t block_size = 32768;
  for (std::size_t at = 0, block_index = 0; at < count; at += block_size, ++block_index) {
    const std::size_t n_input = std::min(block_size, count - at);
    const std::size_t n_a = demod_a.process(std::span<const float>(input_a).subspan(at, n_input), pcm_a);
    const std::size_t n_b = demod_b.process(std::span<const float>(input_b).subspan(at, n_input), pcm_b);
    // Simulate A being selected for the first half and B for the second half.
    // B's DSP state is still advanced while its PCM is not selected.
    if (block_index >= (count / block_size) / 2) {
      if (!switched) { switch_sample = b_output_index; switched = true; }
      selected_b_after_switch.insert(selected_b_after_switch.end(), pcm_b.begin(),
                                     pcm_b.begin() + static_cast<std::ptrdiff_t>(n_b));
    }
    b_output_index += n_b;
    (void)n_a;
  }
  if (!check(selected_b_after_switch.size() > 400,
             "B produces audio after being selected following a long unselected interval")) return false;
  const std::size_t compare_count = std::min(selected_b_after_switch.size(),
                                              reference_b.size() - switch_sample);
  for (std::size_t i = 0; i < compare_count; ++i) {
    if (selected_b_after_switch[i] != reference_b[switch_sample + i])
      return check(false, "B output after switching matches a continuously running reference demodulator");
  }
  return check(b_output_index == reference_b.size(),
               "both independent demodulators advance through every input block");
}

bool non_fusion_audio_ignores_the_last_fusion_lane_selection() {
  // A may be the only queued stream after Fusion -> Off/Best/Combine, even if Fusion
  // previously selected B. The Fusion-only selector must not silence that legacy stream.
  if (!check(kp::AudioDemodBlockQueue::accepts_pcm(false, 0, 1, 7, 7),
             "Off/Best/Combine publish A even when the previous Fusion source was B")) return false;
  if (!check(!kp::AudioDemodBlockQueue::accepts_pcm(true, 0, 1, 7, 7),
             "Fusion still rejects non-selected A while B is selected")) return false;
  if (!check(kp::AudioDemodBlockQueue::accepts_pcm(true, 1, 1, 7, 7),
             "Fusion publishes the selected B lane")) return false;
  return check(!kp::AudioDemodBlockQueue::accepts_pcm(false, 0, 1, 6, 7),
               "stale source generations are rejected in every mode");
}

bool fusion_audio_selection_uses_hysteresis_dwell_and_immediate_loss_fallback() {
  kp::FusionAudioSelector selector(0);
  if (!check(selector.update_fused(1000, 100, 103) == 0, "near-ties retain current source")) return false;
  if (!check(selector.update_fused(1100, 100, 140) == 0, "new lead starts confirmation")) return false;
  if (!check(selector.update_fused(1200, 140, 100) == 0, "brief quality reversal cancels the candidate")) return false;
  if (!check(selector.update_fused(1300, 100, 140) == 0, "new lead must restart confirmation")) return false;
  if (!check(selector.update_fused(1600, 100, 140) == 0, "lead shorter than 350 ms does not switch")) return false;
  if (!check(selector.update_fused(1650, 100, 140) == 1, "stable lead switches after confirmation")) return false;
  if (!check(selector.update_fused(1700, 140, 100) == 1, "reverse lead starts a new confirmation interval")) return false;
  if (!check(selector.update_fused(2050, 140, 100) == 1, "minimum dwell blocks a confirmed early reversal")) return false;
  if (!check(selector.update_fused(2150, 140, 100) == 0, "reverse switch is allowed after minimum dwell")) return false;
  if (!check(selector.update_single(1, 2160) == 1, "SingleB fallback is immediate")) return false;
  return check(selector.update_single(0, 2170) == 0, "SingleA fallback is immediate");
}
}  // namespace

int main() {
  const bool a = recovers_audio_tone_with_subcarrier_frequency_error();
  const bool b = clips_over_deviation_without_pcm_wraparound();
  const bool c = rejects_noise_without_a_stable_sound_subcarrier();
  const bool d = pcm_queue_is_bounded_and_reports_overflow();
  const bool e = pcm_queue_discards_samples_from_previous_watch_generations();
  const bool f = audio_input_queue_is_bounded_and_returns_moved_buffers();
  const bool g = adaptive_channel_filter_preserves_the_configured_sound_subcarrier();
  const bool h = audio_gate_closes_when_a_detected_carrier_is_replaced_by_broadband_noise();
  const bool i = fusion_audio_selection_uses_hysteresis_dwell_and_immediate_loss_fallback();
  const bool j = keeps_both_fusion_audio_demodulators_warm_across_source_switches();
  const bool k = non_fusion_audio_ignores_the_last_fusion_lane_selection();
  const bool ok = a && b && c && d && e && f && g && h && i && j && k;
  std::printf("audio demod: %s\n", ok ? "passed" : "failed");
  return ok ? 0 : 1;
}
