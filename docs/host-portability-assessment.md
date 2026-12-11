# Raspberry Pi host portability assessment

**Status: source-level feasibility assessed; Raspberry Pi hardware validation not performed.**

## Executive decision

The existing native core is substantially more portable than the Android app wrapper suggests. The DSP, decoder, fusion logic and most radio orchestration are already ordinary C++20. The repository also already has a Linux desktop build path (kp_live, kp_sim, kp_replay) and a non-Android CMake configuration. A Raspberry Pi 5 port should therefore be an incremental Linux host target, not a rewrite or a new DSP port.

Recommended order:

1. Bring up one RTL8812BU receiver on Raspberry Pi 5 using the existing Linux kp_live path.
2. Add a Linux display/output host (the current desktop CLI can already emit raw frames to stdout; the optional renderer uses EGL/GLES).
3. Measure one receiver continuously before attempting concurrent streams.
4. Only then test two receivers; treat four as a later scaling experiment, not a committed capability.

No Pi-specific abstraction or code change is justified before the one-device Linux path is measured.

## Source-level dependency map

| Layer | Current implementation | Portability finding |
|---|---|---|
| DSP / demodulation / PAL-NTSC decode | native/dsp/ | C++20; no Android API dependency in the core. Reusable as-is. |
| Fusion algorithms | native/dsp/fusion.* | Standalone C++; existing desktop unit tests. |
| Radio orchestration | native/radio/radio.* and related files | Mostly POSIX/C++; uses std::thread, mutexes, condition variables, environment variables and Linux scheduling helpers. |
| RTL8812BU acquisition | wifi-sdr submodule + devourer + libusb | Already used by the desktop kp_live target. Linux requires libusb access/udev permissions and the same supported adapter/firmware path. |
| Android USB lifecycle | android/.../UsbLink.kt | Android-only: permission dialog, attach/detach broadcasts, USB3 re-enumeration, retry/recovery state machine. Replace at the host edge; do not port this Kotlin class. |
| JNI / application lifecycle | native/jni/fpvdroid_jni.cpp | Android-only JNI entry points, Android logging, native-window/screen construction and app lifecycle. Not part of the Linux core. |
| Android display | native/render/screen.h, front_buffer.*, display_timing.* | Android EGL/native-window/front-buffer and display timing assumptions. Keep out of the Linux target. |
| Video renderer | native/render/video_renderer.* | GLES 3 renderer is largely platform-neutral; desktop CMake already builds it when EGL/GLES development packages are found. Pi 5's VideoCore VII advertises OpenGL ES 3.1 support. |
| Desktop host | native/tools/kp_live.cpp, kp_render.cpp | Existing Linux/desktop starting point. kp_live --frames writes decoded RGBX frames to stdout; kp_render exercises the off-screen EGL renderer. |

The web target independently demonstrates that the DSP and radio can run behind a different host/event boundary, but its WebUSB transport is not a suitable Pi implementation.

## Raspberry Pi 5 platform fit

Raspberry Pi 5 provides a 2.4 GHz quad-core 64-bit Cortex-A76 CPU, VideoCore VII with OpenGL ES 3.1, and two USB 3.0 ports rated for simultaneous 5 Gbit/s operation. This is a credible single-receiver Linux host and a reasonable platform on which to measure two receivers. It is not evidence that the full decoder/fusion workload or any multi-dongle configuration meets real-time deadlines.

### Acquisition bandwidth envelope

The current radio unpacks each captured 64-bit bank word into two 24-bit antenna IQ paths. The in-memory bank representation is therefore 8 bytes per sample word. At the configured 40 MS/s rate this corresponds to an upper-bound payload rate of approximately **320 MB/s per adapter** (40 million × 8 bytes); at 20 MS/s it is approximately **160 MB/s per adapter**. These are arithmetic estimates from the current buffer representation, not measured USB bus rates. USB protocol overhead, controller topology, other devices and buffering reduce usable headroom.

| Concurrent adapters | 40 MS/s buffer-rate estimate | 20 MS/s buffer-rate estimate | Initial judgement |
|---:|---:|---:|---|
| 1 | 320 MB/s | 160 MB/s | First target; plausible, must validate sustained capture and zero/low drops. |
| 2 | 640 MB/s aggregate | 320 MB/s aggregate | Test only after topology and actual bus rates are measured; do not assume both streams fit through one hub. |
| 4 | 1,280 MB/s aggregate | 640 MB/s aggregate | Not a Phase 1 target. Likely requires careful USB topology, lower sample rates or a different acquisition architecture; no feasibility claim yet. |

The two Pi 5 USB 3 ports are specified for simultaneous 5 Gbit/s operation, but that does not establish that four adapters behind hubs will sustain their aggregate traffic. Record lsusb -t, negotiated link speeds, per-device bytes/s, kernel USB errors, radio dropped-bank counters and stream restarts during each test.

### Compute and memory budget

No defensible per-receiver CPU or RAM figure can be derived from source inspection alone. The DSP uses optimized C++ (-O3 -ffast-math); the radio has separate USB, DSP and decoder threads, and existing thread-placement code already has Linux scheduling support. Multi-receiver operation multiplies acquisition and decode work and may contend for the four CPU cores. Frame buffers are relatively small compared with the continuous IQ stream, but queues and per-receiver DSP state must be measured under sustained load.

Use a Pi 5 with **at least 4 GB RAM** for initial engineering tests; 8 GB is preferable if running profiling, display and logging tools alongside the receiver. This is a practical test recommendation, not a measured minimum. Enable active cooling and a stable 5 V supply during sustained full-load tests.

## Minimal host boundary

Do not introduce a broad cross-platform framework. Keep the existing DSP and radio logic intact and isolate only the host-owned edges when a concrete Linux app is required:

1. **USB device lifecycle:** enumerate supported devices, select the adapter, open libusb, handle permissions and disconnect/reconnect. Linux uses udev/group permissions rather than Android's permission dialog and file-descriptor handoff.
2. **Frame sink:** consume the existing decoded-frame callback. Start with stdout/raw-frame output or the existing optional EGL/GLES renderer; add a window-system integration only when the target UI is chosen.
3. **Host diagnostics:** expose the existing radio status, dropped banks, receiver restarts, CPU/memory and latency measurements through a small host-facing interface.
4. **Scheduling:** retain portable defaults; make Linux affinity/priority tuning optional and observable. Never require root merely to pin threads or open the adapter.

Avoid moving USB enumeration into DSP, adding Android types to shared headers, or replacing the current Radio API solely for theoretical portability.

## Staged deployment and acceptance gates

### Stage A — Linux build and replay (no Pi hardware)
- Build the existing desktop target for AArch64 Linux with the project toolchain and pinned submodules.
- Run the complete native CTest suite and replay fixtures.
- Build the optional EGL/GLES renderer where the Mesa or Pi graphics development stack is available.
- Preserve the existing Android build and tests.

**Gate:** AArch64 build and tests pass; no Android regression.

### Stage B — Pi 5 single receiver
- Install a supported 64-bit Raspberry Pi OS.
- Verify adapter VID:PID, board revision, USB 3 link speed and udev permissions.
- Run kp_live --test, then kp_live --watch 5769 --frames (or the current channel).
- Measure for at least 30 minutes: dropped banks, restarts, USB errors, CPU per core, memory, temperature/throttling and video latency.
- Test unplug/replug and recovery.

**Gate:** sustained stable video with no accumulating queue, bounded latency, documented thermal/power state and repeatable recovery.

### Stage C — Pi display host
- Use the existing EGL/GLES renderer if it works on the selected Pi OS graphics stack; otherwise use a minimal Linux frame sink.
- Keep the renderer asynchronous so the decoder never blocks on display.
- Verify frame pacing and measure capture-to-display latency separately from decode latency.

**Gate:** stable presentation without increasing capture drops or introducing an unbounded frame queue.

### Stage D — two receivers
- Enumerate and open two adapters independently; log USB topology and actual per-device throughput.
- First validate independent capture/decode and source selection; only then enable line/pixel fusion.
- Measure CPU saturation, dropped banks, frame alignment/drift, memory, USB errors and incremental latency.

**Gate:** both streams remain stable simultaneously and fusion provides a measured picture-quality benefit without violating the latency budget.

### Stage E — four receivers
Proceed only if Stage D demonstrates sufficient CPU and USB headroom. Test hub/controller topology explicitly; do not extrapolate four-receiver feasibility from two-device success.

## Known unknowns / hardware validation required

- Sustained RTL8812BU throughput and USB scheduling on the exact Pi 5 board, OS/kernel and adapter revision.
- Whether two adapters can be placed on independent USB paths with sufficient real payload headroom.
- ARM64 performance of the full 40 MS/s DSP and fusion workload, including thermal throttling.
- Actual RAM peak under multiple receivers and long-running recordings.
- EGL/GLES window integration and low-latency presentation on the selected Pi OS release.
- Recovery behaviour after USB reset, brownout, adapter disconnect and hub reset.

## Decision

**Proceed with a Linux/AArch64 single-receiver prototype when Phase 1 Android fusion is ready for parallel host work.** The source-level audit does not justify a rewrite, and it does not prove two- or four-receiver performance. Keep Pi support as a staged follow-up with hardware measurements as hard gates.

## Sources

- Raspberry Pi 5 product brief: https://pip-assets.raspberrypi.com/categories/892-raspberry-pi-5/documents/RP-008348-DS-10-raspberry-pi-5-product-brief.pdf
- Project Linux desktop build: scripts/build-desktop.sh, native/CMakeLists.txt
- Android host boundary: android/app/src/main/java/com/fpvdroid/app/UsbLink.kt, native/jni/fpvdroid_jni.cpp
- Existing Linux radio path: native/tools/kp_live.cpp, native/radio/radio.cpp
