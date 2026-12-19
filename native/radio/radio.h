// fpvDROID radio: one RTL8812BU (wifi-sdr Receiver) + a DSP thread, for two systems: analog FPV and HDZero. Modes:
//   scan   - sweep the analog FPV bands at 40 MS/s, list pilots (humps that pass a sync check); then try HDZero's
//            channels where the sweep saw something wide (a lock of the decoder's front end), into the same list
//   watch  - tune to one pilot and decode its video as analog or as HDZero (frames to the FrameSink)
//   test   - stream at a given rate and only count banks (USB/controller soak, no DSP)
//   sweep  - the spectrum page: step across a span over and over for its spectrum alone (no sync check, no picture)
// The Receiver's sink only copies banks into a queue (wifi-sdr rule); everything else runs on the DSP thread.
// Two-antenna combining and off-centre tuning come from Play RX
// (github.com/scerstt/PlayRX, GPL-2.0), a Windows receiver built on kepyur. HDZero is kepyur's own (its decoder is
// dsp/hdz, its half of the radio hdz_watch.h).
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <semaphore>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "blind_spot_repair.h"
#include "combine.h"
#include "decode_queue.h"
#include "diagnostic_metrics.h"
#include "decoder_helps.h"
#include "diversity.h"
#include "fallback_policy.h"
#include "frame_gate.h"
#include "../dsp/audio_demodulator.h"
#include "../dsp/fusion_frame_assembler.h"
#include "../dsp/fusion_line_runtime.h"
#include "gain_control.h"
#include "hdz_scan.h"
#include "hdz_watch.h"
#include "pilots.h"
#include "recording.h"
#include "scan.h"
#include "spectrum.h"
#include "steps.h"
#include "sweep.h"
#include "thread_placement.h"
#include "video.h"

namespace wsdr {
class Receiver;
struct RxStatus;
struct BankMeta;
}

namespace kp {

struct FusionDecodeContext {
  explicit FusionDecodeContext(FrameSink sink)
      : runtime(FusionClockCalibration{}),
        output_sink([this, sink = std::move(sink)](const Frame &frame) {
          // A worker can already be inside assembler.push() when the DSP thread replaces this
          // generation. Serialize publication with deactivate(): after it returns, this context
          // can no longer publish a frame from the old watch.
          std::lock_guard<std::mutex> lock(output_mutex);
          if (active.load(std::memory_order_acquire)) {
            sink(frame);
            if (frame.finished()) {
              assembled_frames.fetch_add(1, std::memory_order_relaxed);
              last_assembled_frame_ns.store(static_cast<int64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                  std::chrono::steady_clock::now().time_since_epoch()).count()), std::memory_order_relaxed);
            }
          }
        }) {
    assembler.prepare(DecoderOpts{}.width);
    // Live Fusion can tolerate short decoder-worker scheduling bursts by repeating the
    // previous row. Identity changes are still rejected before gap filling.
    assembler.set_max_gap_rows(32);
  }
  void deactivate() {
    std::lock_guard<std::mutex> lock(output_mutex);
    active.store(false, std::memory_order_release);
  }
  std::atomic<bool> active{true};
  std::atomic<uint64_t> decoded_rows_a{0}, decoded_rows_b{0};
  std::atomic<uint64_t> queued_rows_a{0}, queued_rows_b{0};
  std::atomic<int64_t> last_line_a_ns{0}, last_line_b_ns{0};
  std::atomic<uint64_t> assembled_frames{0};
  std::atomic<int64_t> last_assembled_frame_ns{0};
  std::mutex output_mutex;
  fusion::FusionLineRuntime runtime;
  fusion::FusionFieldAssembler assembler;
  FrameSink output_sink;
  std::array<uint32_t, kFusionLineMaxWidth> output{};
};

class Radio {
public:
  // frames: the watched channel's pictures, on the decode thread, past the FrameGate; in strips while
  // PictureOpts::strips is on (low latency: Frame::y0, y1). Their LineTimes say when the adapter took them.
  explicit Radio(FrameSink frames, LineSink lines = {});
  ~Radio();
  Radio(const Radio &) = delete;
  Radio &operator=(const Radio &) = delete;

  // fd >= 0: the adapter behind this usbfs fd (Android); fd < 0: the first 8812BU on the bus (desktop).
  // Blocking (~5 s chip bring-up). Throws std::exception with a user-presentable message.
  void open(int fd);
  void close();
  bool is_open() const;
  bool superspeed() const;
  // The DSP thread has stopped because the receiver did (the adapter was lost, or its stream kept failing): the
  // Radio still reads as open, but nothing more will come until open() again (which clears this).
  bool dead() const;

  // Then watch prefer_hz (as prefer_kind) if this scan finds it (or, with nothing found, anyway), else the strongest
  // this scan finds; pilots from earlier scans do not count. prefer_hz 0: the pilot being watched.
  void scan(double prefer_hz = 0, Kind prefer_kind = Kind::Analog);
  // Tune to hz and decode it as `kind`: analog (the settings below that say "watch" are analog's) or HDZero (always
  // at 40 MS/s, the hardware centre on the grid point nearest the channel). Needs no scan, and nothing has to be
  // there.
  void watch(double hz, Kind kind = Kind::Analog);
  void stream_test(int rate_sel, double seconds);
  // Sweep lo..hi at 40 MS/s until the next mode call (sweep.h: a retune every 30 MHz), each step's spectrum into the
  // band picture (spectrum_json). One pass over 300 MHz is 11 or 12 retunes. Scans add their steps to it too. Each
  // sweep step's capture also says what it recognises on the air (sweep.h: StepAnalysers), such as which signals are
  // DJI, HDZero or another digital system (digital.h) and where Wi-Fi networks are (wifi.h); scans do not judge that.
  void sweep(double lo_hz, double hi_hz);
  void idle();
  // The three setters below only take effect at the next watch() (the next tune). Each returns true when it
  // changed something, so that a watch already running has to be started again (watch()) to have it.
  //
  // The rate watch uses (1 = 40 MS/s, the default; 2 = 20 MS/s). A change also clears a 20 MS/s fallback, even
  // one that holds over reopens (FallbackPolicy::watch_rate_set); the same rate again changes nothing.
  bool set_watch_rate(int rate_sel);
  // Gain: fixed, in dB (CCA off, IGI pinned). < 0 = chosen here (gain_control.h: 30 dB, or 15 or 0 while the
  // watched stream would reach the receiver's ceiling; for HDZero the gain that keeps the samples at its level,
  // hdz_gain.h; the change is written to the chip while the stream runs, without a restart); the chip's own gain
  // control is never on (it steps on FM video and each step draws a black streak).
  bool set_gain(double db) { return _gain.set_by_hand(db); }
  // Off-centre tuning (watch only): the hardware centre on the 5 MHz grid ~6 MHz to one side of the pilot at
  // 40 MS/s, so the video never sits on the chip's DC point: its DC filter eats whatever brightness lands there
  // and rings when the picture moves off it (stripes at the left edge, ghost outlines). At 20 MS/s it changes
  // nothing: the stream is only +-10 MHz wide, the video has to stay in its middle, and the centre stays the
  // grid point nearest the pilot (at most 2.5 MHz from it). Off by default.
  bool set_offset_tuning(bool on);
  void set_line_capture_enabled(bool on) { _line_capture_enabled.store(on, std::memory_order_relaxed); }
  bool optical_line_capture_supported() const { return kp::optical_line_capture_supported(_diversity.load(std::memory_order_acquire)); }
  // The hardware centre off-centre tuning picks for a pilot at hz, streaming at fs.
  static double offset_centre(double hz, double fs);
  // Antenna handling. Off/Combine/Best retain the legacy pre-demodulator path. Fusion independently decodes
  // the two same-frequency antenna observations and combines completed rows; it is not a second RF tuner.
  // Takes effect on the next bank, without retuning. Off by default.
  void set_diversity(Diversity d) {
    const Diversity previous = _diversity.exchange(d, std::memory_order_acq_rel);
    if (previous != d) {
      _fusion_init_failed.store(false, std::memory_order_release);
      update_fusion_audio_source(0);
      _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
      kick_audio_worker();
    }
  }

  // Optional analog sound-subcarrier reception. Disabled means no audio DSP work.
  void set_audio_enabled(bool enabled) noexcept {
    const bool previous = _audio_enabled.exchange(enabled, std::memory_order_acq_rel);
    if (previous != enabled) {
      _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
      kick_audio_worker();
    }
  }
  void set_audio_subcarrier_hz(double frequency_hz) noexcept {
    if (!std::isfinite(frequency_hz)) return;
    const double value = std::clamp(frequency_hz, 4'500'000.0, 9'000'000.0);
    const double previous = _audio_subcarrier_hz.exchange(value, std::memory_order_acq_rel);
    if (previous != value) {
      _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
      kick_audio_worker();
    }
  }
  void set_audio_deviation_hz(double deviation_hz) noexcept {
    if (!std::isfinite(deviation_hz)) return;
    const double value = std::clamp(deviation_hz, 25'000.0, 100'000.0);
    const double previous = _audio_deviation_hz.exchange(value, std::memory_order_acq_rel);
    if (previous != value) {
      _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
      kick_audio_worker();
    }
  }
  void set_audio_deemphasis_us(double microseconds) noexcept {
    if (!std::isfinite(microseconds)) return;
    const double value = std::clamp(microseconds, 0.0, 100.0);
    const double previous = _audio_deemphasis_us.exchange(value, std::memory_order_acq_rel);
    if (previous != value) {
      _audio_epoch.fetch_add(1, std::memory_order_acq_rel);
      kick_audio_worker();
    }
  }
  int read_audio(int16_t *output, std::size_t capacity) noexcept {
    if (!output || capacity == 0) return 0;
    if (!_audio_enabled.load(std::memory_order_acquire) ||
        !_audio_streaming.load(std::memory_order_acquire)) {
      _audio_empty_since_ns.store(0, std::memory_order_relaxed);
      return -1;
    }
    const uint64_t epoch = _audio_epoch.load(std::memory_order_acquire);
    const uint64_t source_epoch = _audio_source_epoch.load(std::memory_order_acquire);
    const std::size_t count = _audio_pcm.read(std::span<int16_t>(output, capacity), epoch, source_epoch);
    // If a watch or Fusion source changed while draining, discard this block rather than playing stale audio.
    if (epoch != _audio_epoch.load(std::memory_order_acquire) ||
        source_epoch != _audio_source_epoch.load(std::memory_order_acquire)) {
      _audio_empty_since_ns.store(0, std::memory_order_relaxed);
      return 0;
    }
    if (count == 0) {
      const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
      int64_t since_ns = _audio_empty_since_ns.load(std::memory_order_relaxed);
      if (since_ns == 0) {
        _audio_empty_since_ns.compare_exchange_strong(since_ns, now_ns, std::memory_order_relaxed);
      } else if (now_ns - since_ns >= 40'000'000) {
        _audio_underruns.fetch_add(1, std::memory_order_relaxed);
        _audio_empty_since_ns.store(now_ns, std::memory_order_relaxed);
      }
    } else {
      _audio_empty_since_ns.store(0, std::memory_order_relaxed);
    }
    return static_cast<int>(count);
  }
  uint64_t audio_dropped_samples() const noexcept { return _audio_pcm.dropped_samples(); }
  uint64_t audio_dropped_blocks() const noexcept {
    return _audio_blocks_a.dropped_blocks() + _audio_blocks_b.dropped_blocks();
  }
  uint64_t audio_underruns() const noexcept { return _audio_underruns.load(std::memory_order_relaxed); }
  std::size_t audio_input_queue_depth() const noexcept {
    return _audio_blocks_a.size() + _audio_blocks_b.size();
  }
  std::size_t audio_pcm_queue_depth() const noexcept { return _audio_pcm.size(); }
  double audio_worker_load() const noexcept { return _audio_load.load(std::memory_order_relaxed); }
  // HDZero's OSD, drawn into its pictures (osd_draw.h): the font (0xAARRGGBB pixels, w x h; false: too small), and
  // whether it is drawn (on by default; without a font it is not). Any thread, at once.
  bool set_osd_font(const uint32_t *argb, int w, int h) { return _hdz_settings.osd.set_font(argb, w, h); }
  void set_osd_shown(bool on) { _hdz_settings.osd_shown = on; }
  // HDZero: blocks received badly keep the picture before for a frame or two instead of flashing (on by default:
  // HdzWatch::Settings::hide). Any thread, from the next picture rows.
  void set_hdz_hide(bool on) { _hdz_settings.hide = on; }
  // Debug, HDZero (KP_HDZ_PIN): its front-end thread on the fastest core: 1 always, 0 never, -1 (the default) when
  // one core is faster than all the others and may run at its full clock (thread_placement.h PinRule). Takes effect
  // within 0.1 s.
  void set_hdz_pin(int mode) { _hdz_settings.pin = mode; }
  // The decoder's picture switches (video.h), for the watch that is running and those after it. Takes effect
  // within a line of video (no retune). Any thread.
  void set_picture(const PictureOpts &p) {
    _picture.store(p, std::memory_order_relaxed);
    _hdz_settings.strips = p.strips;  // (HDZero's pictures in strips too)
  }
  struct ComboStatus {
    Diversity mode = Diversity::Off;
    Combiner::Stats s;  // the last second; the time offset between the paths as of its end (none while Off)
  };
  struct FusionStatus {
    bool active = false;
    std::string error;
    FusionClockLockState clock_state = FusionClockLockState::Unlocked;
    size_t queue_depth_a = 0, queue_depth_b = 0;
    uint64_t overflow_a = 0, overflow_b = 0;
    size_t queue_high_water_a = 0, queue_high_water_b = 0;
    int64_t last_overflow_time_a_ns = 0, last_overflow_time_b_ns = 0;
    fusion::FusionRuntimeDiagnostics diagnostics{};
    fusion::FusionAssemblerDiagnostics assembler{};
    uint64_t frame_gate_forwarded = 0, frame_gate_hidden = 0;
    uint64_t decoder_rows_a = 0, decoder_rows_b = 0;
    uint64_t queued_rows_a = 0, queued_rows_b = 0;
    int64_t last_line_a_ns = 0, last_line_b_ns = 0;
    uint64_t assembled_frames = 0;
    int64_t last_assembled_frame_ns = 0;
    uint64_t worker_budget_exhaustions = 0;
  };
  ComboStatus combine_status();
  // Debug switches (the app's "env" extra: KP_CONCEAL, KP_FAST_CPUS, KP_APP_GAIN and the decoder's helps,
  // kDecoderHelps in decoder_helps.h; kp_live reads the same variables once, before open()). All on by default; any
  // may be called from any thread, open or not.
  // Torn frames hidden (FrameGate); off: every frame is shown. Takes effect at once.
  void set_conceal(bool on);
  // The app's own gain control (gain_control.h); off: Gain left to the app is the chip's own gain control again,
  // as it was before (to see the two side by side: its steps, the streaks they draw). Takes effect at the next
  // watch().
  void set_app_gain(bool on) { _gain.set_enabled(on); }
  // The DSP and decode threads kept off the slowest cores (thread_placement.h); off: left to the OS. Takes
  // effect when those threads next start: at the next open() (HDZero's own: with its next watch).
  void set_fast_cores(bool on);
  // One of the decoder's helps by its name in kDecoderHelps (decoder_helps.h), to see each by itself. Takes effect
  // with the next decoder: at the next carrier or rate watched. False: name is not one of them.
  bool set_decoder_help(std::string_view name, bool on) { return _helps.set(name, on); }
  // The Signal tab's Blind spot repair: the adapter's DC filter undone on the watched stream
  // (blind_spot_repair.h), on unless a phone short of processing does without. Takes effect with the next samples.
  void set_blind_spot_repair(bool on) { _repair.set_wanted(on); }
  // Debug (KP_DC): false leaves the filter as it is whatever set_blind_spot_repair() says, to see what undoing it
  // does.
  void set_blind_spot_repair_debug(bool on) { _repair.set_allowed(on); }
  // Debug: save the next `seconds` of watched IQ as PREFIX.cs16 + PREFIX.json (kp_replay reads them), and path B
  // as PREFIX_b.cs16 (recording.h).
  void record(double seconds, const std::string &prefix) { _rec.request(seconds, prefix); }
  // Returns ok or a stable failure code (receiver_closed, insufficient_memory, allocation_failed, ...).
  std::string diagnostic_start(int mode = 0);
  // Polled by the Android diagnostics worker. The 24 MiB mode reports completion as soon
  // as its exact payload budget is reached, or terminates after a bounded input-stall timeout.
  std::string diagnostic_state_json();
  // Stops capture and writes the fully RAM-staged raw stream to path on the caller's (background) thread.
  bool diagnostic_finish(const std::string &path, uint64_t *written_bytes);
  std::string diagnostic_summary_json() const;
  uint64_t diagnostic_dropped() const { return _diagnostic_dropped.load(std::memory_order_relaxed); }
  uint64_t diagnostic_dropped_bytes() const { return _diagnostic_dropped_bytes.load(std::memory_order_relaxed); }
  uint64_t diagnostic_sequence_gaps() const { return _diagnostic_sequence_gaps.load(std::memory_order_relaxed); }

  // For the UI (polled); its "pilots" are the scan under way's, or the last one's, each with its "kind" ("analog",
  // "hdzero"). A watch has its "kind" too, and says of itself in the same keys whichever it is: "decode_load",
  // "snr_db", "video", "antennas". An HDZero watch fills those its own way and adds its detail under "hdz" and
  // "link" (HdzWatch::Status::json). "decode_dropped" counts what both systems' queues after the DSP thread lost
  // since open().
  std::string status_json();
  // The band picture over lo..hi, for the spectrum page (polled while it is shown):
  //   {"first_mhz", "bin_mhz", "db": [dB over the noise floor, null where nothing has been seen],
  //    "carriers": [{"mhz", "width", "snr", "kind"}], "at_mhz": the step being taken now (0: not sweeping or scanning),
  //    "at_width_mhz", "sweeps": passes finished since sweep() (0 while the first is under way),
  //    "signals": [{"lo_mhz", "hi_mhz", "kind", "label", "active"}]}
  // "signals": what sweeps have recognised on the air reaching into lo..hi, each a span of the band, by its "kind":
  //   "dji", "hdzero", "hdzero_narrow" or "digital": digital video (digital.h), the edges of its block as measured.
  //   "label" is the system ("DJI", "HDZero", "HDZero narrow", "Digital"), "active" true (a video link sends all the
  //   time it is on). Kept until the sweeps over it have not found it for 8 s, and after the sweep stops.
  //   "wifi": a Wi-Fi network (wifi.h), the 20, 40, 80 or 160 MHz of its channels; "label" "Wi-Fi 149" or
  //   "Wi-Fi 100-112" (an en dash), "active" once seen in use (false: only its beacons seen). Kept 5 minutes from the
  //   last time a sweep saw it (a quiet one is caught about one pass in eight), and after the sweep stops.
  // Other kinds may join the list (a reader skips one it does not know): "active" says in use, false on the air but
  // idle. A carrier on a signal has that signal's "kind"; one with none is not recognised (analog, or not judged).
  std::string spectrum_json(double lo_hz, double hi_hz);

private:
  struct StaticNoiseStats {
    std::atomic<double> sum{0.0};
    std::atomic<uint64_t> lines{0};
  };
  enum class Mode { Idle, Scan, Watch, Test, Sweep };
  struct Bank {
    std::vector<uint8_t> data;
    uint64_t seq;
    uint32_t gen;
    double fs, centre_hz, shift_hz;
    double t_sampled;  // when its last sample was taken (steady clock, s): it came in, less the adapter's shipping
    double gain_db;    // the gain the chip took it at (wifi-sdr's stamp, BankMeta::gain_db; < 0: not known)
    PipelineTiming pipeline_timing{};
    // It is of the stream tuned to hz at `rate`: not one from before the retune, or the change of rate.
    bool tuned_to(double hz, double rate) const { return std::fabs(centre_hz + shift_hz - hz) <= 1e3 && fs == rate; }
  };
  enum Path { kPathA = 0, kPathB = 1 };
  static constexpr double kFs = 40e6;  // what scans, sweeps and HDZero watches stream at
  void dsp_loop();
  void decode_loop(unsigned path);
  void fusion_loop();
  void kick_fusion_worker() noexcept;
  void on_bank(const uint8_t *b, size_t n, const wsdr::BankMeta &m);
  // watching: for the carrier being watched (its gain: gain_control.h); as analog, off-centre tuning applies (the
  // hardware centre recomputed for this rate); at 40 MS/s on USB 3 its stream keeps more transfers posted
  // (kWatchDepth40 in radio.cpp)
  void tune(double hz, int rate_sel, bool watching = false, Kind kind = Kind::Analog);
  void begin_watch();
  void begin_scan();
  void begin_sweep();
  void begin_test();
  // a watched bank of an analog watch, step by step (handle_watch)
  void handle_watch(Bank &b);
  void new_front_end(const Bank &b);
  void observe_video_line(const CompletedLine &line, const std::shared_ptr<StaticNoiseStats> &stats);
  bool stream_restarted(const Bank &b, int64_t t_ms);
  bool blocks_lost(const Bank &b, int64_t t_ms);
  void fall_back(double hz);
  void take_diversity(double fs);
  void watch_laid_out(const Bank &b, double at_db, bool repair, int64_t t_ms);
  void watch_from_words(const Bank &b, double at_db, int64_t t_ms);
  double repair_gain(double at_db) const;
  void watch_gain(const Bank &b, const GainControl::Looked &a, const GainControl::Looked *lb, double at_db,
                  int64_t t_ms);
  double write_watch_gain();
  std::vector<cf> &path_b(const Bank &b);
  void record_bank(const Bank &b);
  bool snr_due(int64_t t_ms) const;
  void measure_snr(const std::vector<cf> &iq, double fs, double shift_hz, int64_t t_ms);
  void note_combiner(double fs, int64_t t_ms);
  void demod_for_decoder(bool gap, const Bank &bank);
  void demod_for_fusion_decoders(bool gap, const Bank &bank);
  void audio_loop();
  void kick_audio_worker() noexcept;
  void process_audio(const std::vector<float> &discriminator, int source,
                     uint64_t audio_epoch, uint64_t source_epoch);
  void update_fusion_audio_source(int source) noexcept;

  // the steps of a scan or a sweep (_steps), each a retune
  void start_steps(std::vector<double> plan);
  bool next_step();
  bool capture_step(const Bank &b);
  void handle_scan(Bank &b);
  void add_extra_steps(const std::vector<ScanPlan::Extra> &extra);
  void handle_sweep(Bank &b);
  void handle_test(Bank &b);
  void scan_step_done();
  void finish_scan();
  void add_spectrum(const std::vector<float> &db, double centre_hz);
  static void unpack(const Bank &b, Path path, std::vector<cf> &out, GainControl::Looked *looked = nullptr);
  void note_faults(const wsdr::RxStatus &st);  // log each stream restart the receiver has made since the last call
  void log_watch(const wsdr::RxStatus &rs);    // under _m: the watch that is on, in a line of the log

  // HDZero (radio_hdz.cpp). A watch: its start, its banks to its decoder (hdz_watch.h), which ends with the watch,
  // and its gain. The scan's last part, after the analog plan: HDZero's channels worth trying (hdz_scan.h), each a
  // step; then the scan ends (finish_scan).
  void begin_watch_hdz(double hz);
  void handle_watch_hdz(Bank &b);
  void hdz_gain(double level);
  void end_hdz();
  bool start_hdz_steps();
  void handle_scan_hdz(Bank &b);

  std::unique_ptr<wsdr::Receiver> _rx;
  std::mutex _rxm;  // _rx itself (open and close replace it; status_json reads it from another thread)
  mutable std::mutex _m;  // mode, pilots, status fields below
  Mode _mode = Mode::Idle;
  uint64_t _mode_epoch = 0;  // bumped on every mode change; the DSP thread restarts its state
  double _watch_hz = 0, _req_hz = 0;
  int _req_rate = 1;
  int _watch_rate = 1;
  Kind _watch_kind = Kind::Analog;   // what the watch decodes
  Kind _resume_kind = Kind::Analog;  // what the scan's _resume_hz is
  double _gain_max = 0;              // the receiver's top gain (HDZero's follows the level up to it)
  int _paths = 1;                    // the adapter's paths (2: antenna B is there)
  // 40 MS/s giving way to 20 MS/s in a watch. One for the process, like this Radio: open() clears a fallback, but
  // not its "no more falling back", nor a fallback because 40 MS/s never streamed. Locks for itself (taken inside
  // _m where both are needed, never the reverse).
  FallbackPolicy _fb;
  // The adapter's gain: whose it is (set_gain(), set_app_gain()), and the app's pick for the carrier being watched.
  // Its setters and what the status reads of it are for any thread, the rest is the DSP thread's (gain_control.h).
  GainControl _gain;
  std::atomic<PictureOpts> _picture{PictureOpts{}};  // set_picture(); the DSP thread hands it to the decoder
  bool _offset = false;      // off-centre tuning
  bool _dead = false;        // the DSP thread exited because the receiver stopped (cleared by open())
  bool _wedged = false;      // ... because the chip's C2H path wedged: only open() again recovers (RxGaveUp::Wedged)
  Recording _rec;  // record(): the DSP thread writes it, the request is for any thread
  mutable std::mutex _diagnostic_m;
  // wifi-sdr Stream8822b: 8 raw bytes per sample (both 12-bit RX paths packed in one word),
  // 8192 samples per 64 KiB bank, maximum supported rate 40 MS/s.
  static constexpr uint64_t kDiagnosticDurationNs = 5'000'000'000ULL;
  static constexpr uint64_t kDiagnosticByteBudgetBytes = 24ULL * 1024ULL * 1024ULL;
  static constexpr uint64_t kDiagnosticMaxSampleRate = 40'000'000ULL;
  static constexpr uint64_t kDiagnosticBytesPerSample = 8ULL;
  static constexpr uint64_t kDiagnosticMaxBankSamples = 8192ULL;
  static constexpr uint64_t kDiagnosticHeaderBytes = 64ULL;
  static constexpr uint64_t kDiagnosticMaxBanks =
      (kDiagnosticMaxSampleRate * 5ULL + kDiagnosticMaxBankSamples - 1) / kDiagnosticMaxBankSamples;
  static constexpr size_t kDiagnosticCapacityBytes = static_cast<size_t>(
      kDiagnosticMaxSampleRate * kDiagnosticBytesPerSample * 5ULL +
      kDiagnosticMaxBanks * kDiagnosticHeaderBytes + 32ULL * 1024ULL * 1024ULL);
  // A capture can begin part-way through the first bank, requiring one partial leading record
  // plus enough full banks to reach the exact payload budget.
  static constexpr uint64_t kDiagnostic24MiBMaxRecords =
      (kDiagnosticByteBudgetBytes + kDiagnosticMaxBankSamples * kDiagnosticBytesPerSample - 1) /
      (kDiagnosticMaxBankSamples * kDiagnosticBytesPerSample) + 1;
  static constexpr size_t kDiagnostic24MiBCapacityBytes = static_cast<size_t>(
      kDiagnosticByteBudgetBytes + kDiagnostic24MiBMaxRecords * kDiagnosticHeaderBytes);
  std::vector<uint8_t> _diagnostic_bytes;  // fully sized/touched before trigger; no writer during capture
  size_t _diagnostic_size = 0;
  std::atomic<uint64_t> _diagnostic_payload_bytes{0};
  uint64_t _diagnostic_sample_count = 0;
  uint64_t _diagnostic_sample_gaps = 0;
  int64_t _diagnostic_first_sample_ns = 0, _diagnostic_last_sample_ns = 0, _diagnostic_last_sample_period_ns = 0;
  ReceiverSampleTimeline _diagnostic_sample_timeline;
  std::atomic<uint32_t> _diagnostic_producers{0};
  std::atomic<uint32_t> _diagnostic_timing_producers{0};
  DiagnosticStageTiming _diagnostic_dsp_demod;
  DiagnosticStageTiming _diagnostic_decoder_a, _diagnostic_decoder_b;
  DiagnosticStageTiming _diagnostic_decoder_line_a, _diagnostic_decoder_line_b;
  DiagnosticStageTiming _diagnostic_fusion, _diagnostic_frame_output;
  DiagnosticQueueStats _diagnostic_bank_queue, _diagnostic_decode_queue;
  DiagnosticQueueStats _diagnostic_fusion_queue_a, _diagnostic_fusion_queue_b;
  std::atomic<uint64_t> _diagnostic_bank_dropped{0};
  std::atomic<uint64_t> _diagnostic_decode_dropped_a{0}, _diagnostic_decode_dropped_b{0};
  std::atomic<int64_t> _diagnostic_last_bank_drop_ns{0};
  std::atomic<int64_t> _diagnostic_last_decode_drop_a_ns{0}, _diagnostic_last_decode_drop_b_ns{0};
  std::atomic<bool> _diagnostic_active{false};
  // mode: 0 = exact five-second window, 1 = exact 24 MiB raw-payload budget.
  std::atomic<int> _diagnostic_mode{0};
  // stop reason: 0 = running/not yet stopped, 1 = time limit, 2 = byte budget,
  // 3 = input stalled, 4 = explicitly cancelled.
  std::atomic<int> _diagnostic_stop_reason{0};
  std::atomic<uint64_t> _diagnostic_payload_limit_bytes{kDiagnosticMaxSampleRate * kDiagnosticBytesPerSample * 5ULL};
  std::atomic<int64_t> _diagnostic_last_bank_ns{0};
  std::atomic<int64_t> _diagnostic_start_ns{0};
  std::atomic<int64_t> _diagnostic_end_ns{0};
  std::atomic<uint64_t> _diagnostic_dropped{0};
  std::atomic<uint64_t> _diagnostic_dropped_bytes{0};
  std::atomic<uint64_t> _diagnostic_sequence_gaps{0};
  uint64_t _diagnostic_last_saved_seq = 0;
  uint32_t _diagnostic_last_saved_gen = 0;
  bool _diagnostic_have_saved = false;
  Pilots _pilots;  // what the scan under way, or the last one, found (begin_scan empties it)
  BandPicture _band;  // what scans and sweeps have seen, and what sweeps have recognised in it (sweep.h)
  Sweep _sweep;       // the span and the passes of the sweep asked for last
  bool _superspeed = false, _open = false;
  std::string _chip;

  // bank queue
  std::mutex _qm;
  std::condition_variable _qcv;
  std::deque<Bank> _q;
  std::vector<std::vector<uint8_t>> _pool;
  size_t _qcap = 512;  // 100 ms at 40 MS/s
  std::atomic<uint64_t> _banks{0}, _dropped{0};
  StreamAccount _stream_account;  // the stream thread's cost, for the status line of the log (open() restarts it)

  std::thread _dsp;
  std::atomic<bool> _stop{false};
  std::atomic<bool> _started{false};  // open() has the receiver started: only then can it be found stopped

  std::atomic<bool> _fast_cores{true};  // set_fast_cores()
  // times since open() the DSP or the decode thread had lost its cores to Android and was given them back
  // (thread_placement.h CoreKeeper): as a rule two for a trip out of the app and back, one a thread
  std::atomic<uint64_t> _cores_back{0};
  DecoderHelps _helps;  // set_decoder_help()

  // The DSP, antenna-A decoder, antenna-B decoder and fusion assembler have independent workers.
  FrameGate _gate;  // between the decoders and the frame sink: the frames torn by a hole in the stream stop here
  LineSink _line_sink;  // optional diagnostic observer, called only while explicitly enabled
  LineSinkIdentity _line_identity{};
  uint64_t _decoder_instance_generation = 0;
  std::atomic<bool> _line_capture_enabled{false};
  struct FusionWork {
    std::shared_ptr<FusionDecodeContext> context;
    bool gap = false;
  };
  std::thread _decoder, _decoder_b, _fusion_worker, _audio_worker;
  DecodeQueue _decq, _decq_b;
  AudioDemodBlockQueue _audio_blocks_a, _audio_blocks_b;
  std::counting_semaphore<> _audio_wakeup{0};
  std::atomic<bool> _audio_wakeup_pending{false};
  ThreadQueue<FusionWork> _fusionq{128};
  // Coalesced lock-free wake from completed-row callbacks; the 2 ms timed wait also services fallback deadlines.
  std::counting_semaphore<> _fusion_wakeup{0};
  std::atomic<bool> _fusion_wakeup_pending{false};
  std::atomic<double> _worker_load[3]{};

  double _dload = 0;

  // DSP-thread state
  uint64_t _epoch_seen = ~0ull;
  uint64_t _faults_seen = 0;  // the receiver's restart count as last logged
  std::shared_ptr<FrontEnd> _fe;
  std::shared_ptr<FrontEnd> _fe_b;  // independent antenna-B decoder, enabled only in fusion mode
  std::shared_ptr<FusionDecodeContext> _fusion_context;
  LineSinkIdentity _line_identity_b{};
  uint32_t _watch_gen = ~0u;  // the stream the watch's last bank was of (either system's; none yet: ~0)
  uint64_t _watch_seq = 0;  // the last bank this watch took (with _watch_gen: does the next one follow on from it?)
  // Stream-thread-owned sample clock: receiver sequence, not USB callback arrival, advances live decoder time.
  ReceiverSampleTimeline _live_sample_timeline;
  // live SNR of the watched carrier: a spectrum of kPsdSpan of IQ every kSnrEveryMs
  std::unique_ptr<Psd> _snr_psd;
  size_t _snr_have = 0, _snr_need = 0;
  int64_t _snr_t_ms = 0;
  float _snr_db = -1;  // < 0: none yet (under _m)
  double _fe_fs = 0, _fe_shift = 0;
  // The bank in hand: path A, or the stream the combiner made of both paths; and path B where it was laid out
  // (path_b(), watch_laid_out()).
  std::vector<cf> _iq, _iqb;
  // Audio is produced only by the DSP thread and consumed by the Android AudioTrack thread.
  AudioPcmQueue _audio_pcm;
  AudioDemodulator _audio_demod;
  std::atomic<bool> _audio_enabled{false}, _audio_streaming{false};
  std::atomic<uint64_t> _audio_underruns{0};
  std::atomic<int64_t> _audio_empty_since_ns{0};
  std::atomic<double> _audio_load{0.0};
  std::atomic<uint64_t> _audio_epoch{0}, _audio_source_epoch{0};
  std::atomic<double> _audio_subcarrier_hz{AudioDemodulator::kDefaultSubcarrierHz};
  std::atomic<double> _audio_deviation_hz{AudioDemodulator::kDefaultDeviationHz};
  std::atomic<double> _audio_deemphasis_us{75.0};
  std::atomic<int> _fusion_audio_source{0};  // 0=A, 1=B; selected from actual Fusion output contribution.
  uint64_t _audio_seen_epoch = ~0ull, _audio_seen_source_epoch = ~0ull;  // Audio-worker-owned generations.
  int _audio_last_source = -1;                // Audio-worker-owned source identity.
  int16_t _audio_last_pcm = 0;
  bool _iqb_fresh = false;    // _iqb is this bank's
  StampedGain _stamps;  // the gain each watched bank was taken at
  // Blind spot repair: the adapter's DC filter undone, each path's samples by a stage of their own. Its setters
  // are for any thread, the rest is this thread's (blind_spot_repair.h).
  BlindSpotRepair _repair;
  // two-antenna video
  std::atomic<Diversity> _diversity{Diversity::Off};
  // Avoid retrying a failed Fusion topology allocation on every incoming bank.
  std::atomic<bool> _fusion_init_failed{false};
  Diversity _bank_diversity = Diversity::Off;  // _diversity as the bank in hand took it (take_diversity)
  bool both_paths() const { return _bank_diversity == Diversity::Combine || _bank_diversity == Diversity::Best; }  // combiner path B
  bool fusion_paths() const { return _bank_diversity == Diversity::Fusion; }  // independent same-frequency decoders
  Combiner _combiner;
  int64_t _comb_t0_ms = 0;
  ComboStatus _comb_status;  // under _m
  FusionStatus _fusion_status;  // published by the decode worker, read under _m
  int64_t _fusion_status_t_ms = 0;  // decode worker only
  uint64_t _fusion_worker_budget_exhaustions = 0;  // fusion worker only
  // scan, and sweep
  Steps _steps;  // the retunes of the scan or of the sweep's pass, and the capture of the one under way
  ScanPlan _scan;  // the scan's plan, and its extra steps for signals its steps see cut by an edge
  // The scan's progress as status_json() shows it (steps done, of how many: the plan's and the extra steps given so
  // far, so the count can grow while the scan runs). Atomic: read there while the DSP thread moves it on, and set
  // back to the start by scan() for the status to show until that thread takes the new scan up.
  std::atomic<size_t> _step{0}, _plan_n{0};
  std::vector<Hump> _humps;  // this step's candidates (from the first kPsdSpan of the capture)
  StepAnalysers _analysers;  // what each sweep step's capture is measured for (sweep.h)
  double _resume_hz = 0;
  // The scan's last part: the HDZero channels it tries, one a step (empty until its analog part is done, and when
  // none is worth a try), and the steps the analog part took (the progress counts on from there).
  std::vector<HdzTry> _hdz_try;
  size_t _scan_analog_n = 0;
  // test
  uint64_t _test_banks = 0, _test_gaps = 0, _test_last_seq = 0, _test_runs = 0;
  uint32_t _test_gen = 0;
  int64_t _test_t0_ms = 0;
  std::atomic<int64_t> _test_end_ms{0};  // set by stream_test() on the caller's thread
  double _test_fs = 0;
  std::string _test_result;
  // load
  double _busy_s = 0, _load = 0;
  int64_t _load_t0_ms = 0;
  uint64_t _status_ticks = 0;
  // video stats for status
  DecoderStats _vstats;
  // The current front end's lock-free quality accumulator; older callbacks retain their own.
  std::shared_ptr<StaticNoiseStats> _static_noise_stats = std::make_shared<StaticNoiseStats>();
  uint64_t _frames_at_last = 0;
  int64_t _fps_t0_ms = 0;
  float _fps = 0;

  // HDZero: what the app has set for every watch of it, and the decoder of the one that is on (hdz_watch.h): made by
  // the DSP thread with the watch's first bank, replaced under _m (the status reads it there).
  HdzWatch::Settings _hdz_settings;
  std::unique_ptr<HdzWatch> _hdz;
  hdz::Band _hdz_band = hdz::Band::Wide;  // DSP thread: the band the HDZero watch is made in (radio_hdz.cpp)
  uint64_t _hdz_lost = 0;  // under _m: what the HDZero watches since open() lost in their queues, but the one on
};

int64_t now_ms();

}  // namespace kp
