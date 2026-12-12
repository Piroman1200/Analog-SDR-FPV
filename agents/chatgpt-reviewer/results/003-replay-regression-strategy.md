# TASK TEST-001 — Build, replay and regression strategy

- **STATUS:** COMPLETE (design/audit only; no implementation)
- **OWNER:** ChatGPT Reviewer
- **DATE:** 2026-12-09
- **BASE:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`

## 1. Executive summary

The repository already has a useful hardware-free test foundation:
- 11 desktop CTest suites when `FPVDROID_RADIO=ON` (10 with radio disabled).
- Deterministic synthetic analog-IQ generation (`kp_gen`), IQ replay (`kp_replay`), and a simulated live receiver (`kp_sim`).
- A simulated bank-drop and stream-restart path in `kp_sim`.
- Robolectric/JUnit Android scenario tests with a fake native engine.
- A screen-latency arithmetic test.

The largest gap is **CI integration**: the only workflow is `.github/workflows/android.yml`, triggered by pushes to `main` and manual dispatch. It builds and publishes a signed release APK, but does not run CTest or Robolectric tests and does not run on pull requests. The existing native and Android tests are therefore not automatic PR gates.

Recommendation: **CONDITIONAL GO** for a staged, deterministic CI strategy using the tools already in the repository. No new large test framework is needed. Add a PR workflow for desktop CTest, Android unit tests and a debug APK build; add a small machine-checking replay smoke harness; keep USB/RF/display validation as a separate manual or self-hosted hardware tier.

## 2. Build and test dependency map

```mermaid
flowchart TD
  DSP["fpvdroid_dsp\nC++20 DSP, IQ/FM, sync and analog video"]
  HDZ["hdz_dsp\nHDZero decoder"]
  WSDR["wifi-sdr / devourer / libusb\nUSB adapter acquisition"]
  RADIO["fpvdroid_radio\nscan, watch, queue, recording, frame gate"]
  RENDER["fpvdroid_render\nEGL/GLES display and latency"]
  JNI["fpvdroid JNI shared library"]
  UI["Android Kotlin UI / UsbLink"]
  TOOLS["kp_gen / kp_replay / kp_sim / kp_live / hdz_replay / kp_render"]
  TESTS["Native CTest executables"]
  ROBO["Robolectric tests + FakeEngine"]
  DSP --> RADIO
  HDZ --> RADIO
  WSDR --> RADIO
  DSP --> RENDER
  RADIO --> JNI
  RENDER --> JNI
  JNI --> UI
  DSP --> TOOLS
  RADIO --> TOOLS
  HDZ --> TOOLS
  DSP --> TESTS
  RADIO --> TESTS
  HDZ --> TESTS
  UI --> ROBO
```

Source-backed boundaries:
- `fpvdroid_dsp` is a static C++20 library with no USB dependency. It contains the analog front end, discriminator, sync/field tracking, channel filtering, colour filtering and video decode.
- `hdz_dsp` is the separate HDZero decoder library.
- `fpvdroid_radio` owns the scan/watch/sweep path, recording, frame gate, queueing and radio status. With `FPVDROID_RADIO=ON`, it links `wsdrcore` from wifi-sdr/devourer/libusb.
- `fpvdroid_render` is GLESv3/EGL on Android. A desktop renderer target (`kp_render`) is conditional on EGL and GLES 3 development libraries being found.
- `fpvdroid` is the Android JNI shared library linking radio, render, Android and log.
- Desktop tools are separate executables. `kp_replay` exercises the DSP/video decoder without an adapter; `kp_sim` links the radio pipeline but substitutes a simulated `wsdr::Receiver`; `kp_live` uses a real adapter.
- Android tests use `FakeEngine`, which models JNI calls and radio status. They test Kotlin/UI/USB state handling, not the native library or real USB hardware.

## 3. Existing tests and replay tools

### Native CTest suites

`native/CMakeLists.txt` registers these desktop-only tests with CTest:

| CTest name | Executable | Current coverage |
|---|---|---|
| `radio` | `kp_radio_tests` | Queue and frame-gate rules, fallback policy, recording behaviour and radio helper logic. Includes dropped frames and stream-generation gaps. |
| `scan` | `kp_scan_tests` | Scan plan, pilot listing, extra retunes and post-scan watch choices. |
| `decoder` | `kp_decoder_tests` | Synthetic sync tracking, line timing, field rhythm, picture window, strips and picture filters. |
| `weak_signal` | `kp_weak_signal_tests` | Decoder lock and tracking under synthetic weak/noisy signals. |
| `dc` | `kp_dc_tests` | Adapter DC-filter restoration against a synthetic carrier/chip model. |
| `spectrum` | `kp_spectrum_tests` | Spectrum sweep/FFT and band display rules. |
| `digital` | `kp_digital_tests` | Digital-signal classification from synthetic IQ/sweep data. |
| `wifi` | `kp_wifi_tests` | Wi-Fi burst/beacon classification from synthetic IQ/sweep data. |
| `hdz` | `kp_hdz_tests` | HDZero decoder and OSD behaviour on a synthetic transmitter. |
| `hdz_watch` | `kp_hdz_watch_tests` | HDZero watch path fed synthetic adapter-format banks; built only with `FPVDROID_RADIO=ON`. |
| `screen` | `kp_screen_tests` | `LatencyMeter` calculations, dropped/replaced presents and latency JSON/log formatting; no GL or physical display. |

The tests use small in-file `CHECK` harnesses rather than GoogleTest. Most are deterministic and need no physical adapter. The decoder unit tests synthesize the discriminator/video signal directly; the replay tools below exercise the wider RF-IQ-to-video path.

### Existing hardware-free test tools

- **`kp_gen`** creates deterministic synthetic recordings at 40 MS/s: analog NTSC by default, PAL with `--pal`, plus digital/HDZero/Wi-Fi test signals. It writes `.cs16` and `.json`. Its noise generators use fixed seeds.
- **`kp_replay`** runs scanner DSP and the analog video decoder over `.cs16 + .json` or SigMF `.sigmf-data + .sigmf-meta`. It can emit RGBX frames (`--frames`), a per-block line/field/lock grid (`--grid FILE`), and inject frequency shifts, CNR/noise, sync-level flashes, fades, loops and missing samples (`--drop T:N`).
- **`kp_sim`** runs the actual radio scan/watch code with a fake 8812BU receiver that plays a recording at real-time bank pacing. It can drop every Nth bank (`KP_SIM_DROP_EVERY`), restart the stream every N milliseconds (`KP_SIM_RESTART_EVERY_MS`), simulate USB2 (`KP_SIM_USB2`) and offset path B (`KP_SIM_LEAD_NS`). It can exercise scan → pick → watch without USB hardware.
- **`hdz_replay`** replays HDZero IQ recordings and can emit decoded frames. It is separate from the analog decoder path.
- **`kp_live`** uses a real adapter on a desktop host and supports scan/watch/stream-test modes; it is hardware-dependent.
- **`kp_render`** renders a supplied frame or test card off-screen when EGL/GLES 3 is available.

The `kp_sim` path is not a two-adapter simulator: its path B is a synthetic second antenna derived from path A, with a phase rotation, attenuation, noise and optional sample lead. It is useful for radio lifecycle and diversity tests but does not establish independent-receiver or real RF performance.

### Android tests

- JUnit 4.13.2 + Robolectric 4.17; Android resources are included in local unit tests.
- `AppHarness` creates the Activity and a scripted `FakeEngine`; the fake deliberately models native calls/status but does not load JNI.
- `UsbLinkScenariosTest` covers permission requests, open retry, unplug/replug, dead/wedged/stalled receiver recovery, USB3 re-enumeration, USB2 state and stream-stall handling.
- Scenario tests cover MainActivity, display, menu, scan results, spectrum and HDZero state.
- `MenuScreenshotTest` renders UI states to PNGs. It generates images; it does not currently compare them with committed golden screenshots.
- There is no `src/androidTest` tree or connected-device instrumentation suite.

## 4. Exact build and test commands

Run from the repository root. The pinned `shell.nix` provides the CMake/Ninja toolchain, MIPS binutils needed to assemble the adapter streamer, libusb, Android SDK/NDK, JDK 17, Gradle, FFmpeg and the optional Emscripten tools.

**Desktop build and native tests (no RF hardware):**

```sh
nix-shell --run "scripts/build-desktop.sh"
```

This configures `native/CMakeLists.txt`, builds `kp_replay`, `kp_live`, `kp_sim`, `kp_gen`, all native test executables and `hdz_replay`, then runs:

```sh
ctest --test-dir build/desktop --output-on-failure
```

`kp_render` is built only when EGL + GLES 3 development packages are detected.

**Android unit tests (Robolectric):**

```sh
nix-shell --run "cd android && gradle --no-daemon testDebugUnitTest"
```

**Android debug APK:**

```sh
nix-shell --run "scripts/build-android.sh debug"
```

**Android screenshot artefacts:**

```sh
nix-shell --run "cd android && gradle --no-daemon testDebugUnitTest --tests com.fpvdroid.app.MenuScreenshotTest -Pshots=/tmp/menu"
```

**Optional WebAssembly build:**

```sh
nix-shell --arg web true --run "scripts/build-web.sh"
```

The existing phone-side USB stress helper is `scripts/phone.sh usbtest`: the development guide describes a 60-second 40 MS/s run, a 60-second 20 MS/s run, then scan/watch with logs under `logs/`. This is a hardware tier, not a CI test.

## 5. Proposed deterministic replay suite

Use the existing tools first; add only a small wrapper that parses outputs and returns nonzero on failed expectations. At present, `kp_replay` prints lock/frame/grid statistics but returns success on normal completion even if lock was never acquired. `kp_sim` prints status continuously and is interactive until signalled. Neither is yet a complete CI assertion interface.

### Dataset format

Current formats:
- `.cs16`: interleaved signed 16-bit I,Q pairs. The adapter's 12-bit values are stored as `value << 4`. `kp_gen` writes 40 MS/s by default.
- `.json`: `kp_gen` writes `sample_rate`, `centre_hz`, `vtx_hz` and `synthetic`; app recordings write `format`, `sample_rate`, `centre_hz`, `shift_hz`, `samples`, `source`, `gain_db` and optional `path_b`.
- Optional path B is a sibling `NAME_b.cs16`; its metadata is referenced by path A's JSON.
- SigMF data/metadata pairs are accepted by `kp_replay`.

The current sidecar metadata is not fully normalized and does not explicitly identify endianness, I/Q packing, ADC bit depth or a schema version. For a stable regression corpus, add a versioned test manifest beside each fixture with:
- `format`, `endianness`, `layout` (`iq-interleaved`), `sample_bits`, `stored_bits`, `scale_shift`;
- `sample_rate_hz`, `centre_hz`, `vtx_hz` or `shift_hz`, `sample_count`, `path_b` if present;
- expected `video_standard`, line period, expected frame dimensions/rate, clean-lock window and injected impairment list;
- SHA-256 for each data file, generator command/version, source/hardware/adapter/gain metadata and licence/provenance for any real capture.

Keep compact synthetic fixtures generated by `kp_gen` in CI. Store larger real RF captures as versioned release assets or LFS objects with checksums and provenance; do not make a test silently depend on an unpinned personal recording.

### Cases to gate

| Case | Fixture / injection | Assertions |
|---|---|---|
| Clean NTSC | `kp_gen` default analog signal; replay with `kp_replay --grid` | Correct NTSC standard; nominal 63.5556 µs line period; no subsequent losses on the clean interval; frames emitted continuously. Establish a separate measured RF-IQ-to-lock budget. The existing 100 ms `kLockS` target is from direct synthetic discriminator-input decoder tests, not an end-to-end `kp_replay` acceptance test. |
| Clean PAL | `kp_gen --pal`; replay with `kp_replay --grid --frames` | Correct PAL standard; nominal 64.0 µs line period; correct field cadence and colour enabled. Add explicit colour-bar checks for PAL V alternation/burst phase, not only grey sync lock. |
| Noise / fades | `kp_replay --cnr`, `--fade`, `--fades` | Lock/hold/coast behaviour stays within agreed bounds; no crash or unbounded queue growth; report losses/rephases/frames. |
| Missing samples | `kp_replay --drop T:N` at known offsets | The grid shows the discontinuity; no stale partial frame is presented; lock recovers within the agreed frame/field bound. |
| Missing USB banks | `KP_SIM_DROP_EVERY=N kp_sim --watch` | Sequence gaps and `mid_drops` are accounted for; stream fallback/recovery is correct; no unbounded memory growth. |
| Stream restart | `KP_SIM_RESTART_EVERY_MS=N kp_sim --watch` | Generation changes are observed; the old partial frame is concealed; the decoder reacquires within the agreed bound; the process remains live. |
| Scan → pick → watch | `kp_gen` fixture + `KP_SIM_FILE=... kp_sim --scan` | Expected pilot is found and selected; watch reaches lock; no adapter/USB hardware required. |
| Frame continuity | `kp_replay --frames` and `--grid` for sample-drop cases; `KP_SIM_FILE=... kp_sim --watch --frames` for bank-drop/restart cases | Monotonic line/field progression, expected frame count/rate and stable colour bars; after a simulated stream-generation change, no stale partial frame is emitted and the next valid picture is gated until reacquired. |
| Screen timing | Existing `kp_screen_tests` plus physical device measurement | Unit test validates latency math/JSON; device test records median/p95 line-to-present and display timestamps. Do not equate the unit test with glass-to-screen latency. |
| Single-receiver reference | Fixed fixture + raw RGBX output | On the same runner/toolchain, compare the one-receiver output byte-for-byte to the approved baseline; any intentional golden update requires review. Cross-architecture builds may need numeric/image tolerances because DSP uses `-ffast-math`. |

The existing decoder unit-test generator covers NTSC and PAL timing and synthetic sync; the RF-IQ generator/replayer adds the full demodulator path. Do not substitute the grey discriminator-only test for colour-bar and chroma-phase coverage.

## 6. Proposed CI matrix

| Job | Trigger | Work | Hardware / secrets |
|---|---|---|---|
| `linux-native` | Pull request + push to main | Initialize libusb/wifi-sdr/nested devourer submodules; enter pinned Nix shell; run `scripts/build-desktop.sh`; publish CTest logs and replay grid/frame artefacts. | No RF adapter; no release secrets. |
| `replay-smoke` | Pull request + push to main | Generate deterministic PAL/NTSC fixtures with `kp_gen`; run `kp_replay` and `kp_sim` with clean, drop and restart cases; parse explicit expected metrics. | No RF adapter. |
| `android-unit` | Pull request + push to main | Run `gradle testDebugUnitTest`; upload screenshot PNGs on failure or as an optional artifact. | Robolectric only; no phone. |
| `android-debug-apk` | Pull request + push to main | Run `scripts/build-android.sh debug`; optionally build `-Pabi=x86_64` as a separate emulator ABI check. | No signing secret; no phone. |
| `web-build` | Pull request + push to main, if web is release-critical | Run `scripts/build-web.sh` in the web Nix shell and smoke-test the generated site. | No RF hardware. |
| `android-hardware` | Manual / scheduled self-hosted runner | Run USB3/USB2 stress, permission/re-enumeration, real 40 MS/s stream, RF scan/watch and restart tests; collect logs/status. | Physical Android phone, known adapter and controlled analog VTX/test signal. |
| `display-latency` | Manual / release candidate | Measure actual line-to-display latency using display timestamps and the existing high-speed-camera/LED method; record median/p95 and refresh mode. | Physical phone/display and measurement camera. |

Keep the existing signed release workflow separate: it needs the release keystore secret and publishes tags/releases. PR CI should build a debug APK and must not require or expose release-signing secrets.

The current `.github/workflows/android.yml` has only `push: branches: [main]` and `workflow_dispatch`; it builds/signs the release APK and publishes it. It has no `pull_request` trigger, no CTest job, no Robolectric task and no replay smoke test.

## 7. Acceptance criteria and limits

**Proposed exit criteria for the test strategy implementation:**
1. A clean checkout with documented submodule initialization can run the desktop build and all 11 CTest suites from one command.
2. Android Robolectric tests and a debug APK build run on PRs without release secrets.
3. PAL and NTSC synthetic RF-IQ fixtures both produce the correct standard, stable line/field lock and colour output.
4. Sample drops, whole-bank drops and stream restarts are deterministic and assert bounded recovery/no stale partial frames.
5. The replay smoke harness returns nonzero on failed lock/frame expectations; it does not rely on a human reading stderr.
6. Hardware-only USB/RF/display tests are clearly separated and report adapter/phone/OS/refresh-rate details.
7. The single-receiver baseline remains the reference; tests do not require live RF for ordinary PRs.

**Limits found**
- No `.cs16`, SigMF, raw video or other capture fixtures are checked into the current tree.
- The development guide says fpvDROID's HDZero tests are synthetic; historical real-VTX recordings are not public test fixtures.
- `kp_replay` is currently a diagnostic/bench tool, not a pass/fail CLI. `kp_sim` is a real-time simulation tool, not a bounded CI test runner.
- Robolectric tests do not call the native JNI implementation. Native tests do not exercise Android USB permission APIs or actual device detach/re-enumeration.
- `kp_screen_tests` validates latency calculations, not actual glass-to-screen latency.
- `kp_hdz_watch_tests` is an HDZero watch test; analog full-path replay currently relies on `kp_replay` / `kp_sim` rather than a dedicated analog watch CTest.
- The desktop watch simulator uses synthetic path B and is not evidence of two independent receivers.
- No build or test command was executed for this design-only task.

## 8. Source references

- [Native CMake targets and CTest registrations](../../../native/CMakeLists.txt)
- [Desktop build script](../../../scripts/build-desktop.sh)
- [Android build script](../../../scripts/build-android.sh)
- [Web build script](../../../scripts/build-web.sh)
- [Pinned Nix toolchain](../../../shell.nix)
- [Android Gradle and Robolectric configuration](../../../android/app/build.gradle.kts)
- [Android CI workflow](../../../.github/workflows/android.yml)
- [Development guide: tests, desktop bench and build commands](../../../docs/development.md)
- [Synthetic IQ generator](../../../native/tools/kp_gen.cpp)
- [IQ replay tool](../../../native/tools/kp_replay.cpp)
- [Simulated receiver](../../../native/tools/sim_receiver.cpp)
- [Radio tests](../../../native/tests/radio_tests.cpp)
- [Decoder tests and synthetic PAL/NTSC generator](../../../native/tests/decoder_tests.cpp), [shared test signal](../../../native/tests/decoder_tests.h)
- [Screen latency tests](../../../native/tests/screen_tests.cpp)
- [Android fake native engine](../../../android/app/src/test/java/com/fpvdroid/app/FakeEngine.kt)
- [Android USB lifecycle scenarios](../../../android/app/src/test/java/com/fpvdroid/app/UsbLinkScenariosTest.kt)

## Handoff

- Branch: `reviewer/test-001`
- Deliverable: `agents/chatgpt-reviewer/results/003-replay-regression-strategy.md`
- Research/design only. No application source, build scripts, test fixtures or CI files changed.

## REVIEW CORRECTIONS — REPLAY ACCEPTANCE BOUNDARIES (2026-12-10)

Review correction: the 100 ms lock constant is `kLockS` in `native/tests/decoder_tests.h`. It is used by direct synthetic discriminator-input decoder tests (e.g. minimum expected pictures after the acquisition allowance); it is not an end-to-end RF-IQ `kp_replay` result. The clean RF-IQ replay case now requires its own measured acquisition budget instead of borrowing the unit-test bound.

Frame-continuity coverage is also split by fault layer: `kp_replay` can inject missing IQ samples; `kp_sim` can inject whole-bank drops and stream-generation restarts. Use the latter with `--frames` when asserting that a generation change does not leak a stale partial frame.

These changes clarify the existing design only. No tests, builds or CI jobs were run or changed.