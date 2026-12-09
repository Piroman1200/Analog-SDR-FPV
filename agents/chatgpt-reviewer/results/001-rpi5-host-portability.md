# TASK HOST-001 — Raspberry Pi 5 host portability and resource budget

- **STATUS:** COMPLETE (architecture/resource assessment only; no code changes)
- **OWNER:** ChatGPT Reviewer
- **DATE:** 2026-12-09
- **TARGET:** Raspberry Pi 5, 2 GB RAM, 64-bit Raspberry Pi OS/Linux
- **SCOPE:** Existing native capture/DSP portability, display boundary, and theoretical 1/2/4 receiver budgets. Multi-adapter runtime implementation remains assigned to Codex under RT-001.

## 1. Executive conclusion

<badge color="success">CONDITIONAL GO</badge> **A Raspberry Pi 5 2 GB is a credible single-receiver Linux host and a plausible two-receiver host after the multi-adapter runtime exists.** The current repository already has a Linux/libusb capture executable and a non-Android CMake build. The DSP uses compiler vector extensions that map to NEON on AArch64, and the Pi 5 GPU supports GLES 3.1.

The Android application itself is not a direct Linux port: Kotlin UI, Android USB permission/descriptor handling, JNI surface acquisition and Android display-timing code need a Linux host layer. The native DSP/radio code is much more reusable than the Android shell.

The main scaling limits are **CPU, USB topology and peripheral power**, not the 2 GB RAM capacity:
- One 40 MS/s receiver transfers about **320 MB/s** over USB 3.
- Two 40 MS/s receivers can be placed one per Pi 5 USB 3 port; each port supports simultaneous 5 Gbps operation.
- Four 20 MS/s receivers are bandwidth-plausible only with two powered USB 3 hubs, two receivers per port, and a 20 MS/s mode; CPU load is likely tight.
- Four 40 MS/s receivers are not feasible on the two built-in USB 3 ports.
- The current `Radio` class contains one `wsdr::Receiver`; the 2/4-receiver rows below are future host budgets, not a claim that the current application supports them.

No Pi 5 benchmark or hardware test was run. CPU estimates are planning ranges and must be replaced with measurements on the target board.

## 2. What the Pi 5 provides

Raspberry Pi's current product brief specifies:
- Broadcom BCM2712, **four 64-bit Cortex-A76 cores at 2.4 GHz**.
- 2 GB LPDDR4X-4267 on the requested variant; the CPU/GPU/I/O architecture is the same family as the larger-memory variants.
- VideoCore VII GPU with **OpenGL ES 3.1**.
- **Two USB 3.0 ports, each capable of simultaneous 5 Gbps operation**, plus two USB 2.0 ports.
- 5 V / 5 A USB-C power input for the full peripheral-power budget.

Raspberry Pi's processor documentation gives up to **17 GB/s** memory bandwidth. The RP1 documentation describes two USB host controllers, each providing a USB 3 port and USB 2 port; the two USB 3 ports are not one shared 5 Gbps hub. This makes the Pi 5 materially better for multiple high-throughput USB receivers than the Pi 4.

Sources:
- [Raspberry Pi 5 product brief](https://pip-assets.raspberrypi.com/categories/892-raspberry-pi-5/documents/RP-008348-DS-10-raspberry-pi-5-product-brief.pdf)
- [BCM2712 processor documentation](https://www.raspberrypi.com/documentation/computers/processors.html)
- [Raspberry Pi I/O controllers / RP1](https://www.raspberrypi.com/documentation/computers/io-controllers.html)
- [Raspberry Pi 5 USB topology explanation](https://www.raspberrypi.com/news/rp1-the-silicon-controlling-raspberry-pi-5-i-o-designed-here-at-raspberry-pi/)

## 3. USB bandwidth and buffer budget

### Per-adapter stream rate

At the pinned wifi-sdr revision:
- `Stream8822b::kBankBytes = 0x10000` = 65,536 bytes.
- `kBankSamples = kBankBytes / 8` = 8,192 samples.
- The bank is an array of little-endian 64-bit LA words: **8 bytes per complex sample slot**. The word carries both antenna paths; wifi-sdr explicitly notes that path B costs no extra USB bandwidth.
- The sample rate is `80 MHz >> rate_sel`.

Therefore the steady USB payload is:

```text
40 MS/s × 8 bytes = 320 MB/s = 2.56 Gbit/s
20 MS/s × 8 bytes = 160 MB/s = 1.28 Gbit/s
 5 MS/s × 8 bytes =  40 MB/s = 0.32 Gbit/s
2.5 MS/s × 8 bytes = 20 MB/s = 0.16 Gbit/s
```

The wifi-sdr source comments corroborate the USB 2 ceiling: about 44 MB/s measured C2H, with 5 MS/s (40 MB/s) the continuous ceiling. USB 3 supports continuous 40 MS/s for 8812BU. These are stream payload rates before USB protocol overhead.

A 5 Gbps USB 3 link has a 4 Gbps / 500 MB/s upper payload bound after 8b/10b line coding, before bulk protocol overhead. One 40 MS/s adapter therefore consumes about 64% of that theoretical payload ceiling on its port. Do not put two 40 MS/s adapters behind one USB 3 hub and expect full rate.

### USB transfer-ring memory

The libusb reader allocates **16 KiB per posted bulk-IN transfer**. The current radio sets a 40 MS/s watch depth of 768 transfers; the 20 MS/s path uses 256:
- 40 MS/s: `768 × 16 KiB = 12 MiB` posted transfer buffers per receiver.
- 20 MS/s: `256 × 16 KiB = 4 MiB` posted transfer buffers per receiver.
- Add a 64 KiB bank staging buffer, I/Q working vectors, queues and decoded frame buffers. These add memory but are smaller than the transfer ring in this estimate.

### 1 / 2 / 4 receiver scenarios

The following assumes one 8812BU-class stream per receiver. USB figures are decimal MB/s; CPU estimates are explicitly unbenchmarked planning ranges.

| Future configuration | Raw USB payload | Pi 5 port placement | Transfer-ring memory | CPU planning estimate | Assessment |
|---|---:|---|---:|---:|---|
| 1 × 40 MS/s | 320 MB/s | One dedicated USB 3 port | ~12 MiB | ~1.5–2 core-equivalents | **Likely feasible** with active cooling. |
| 2 × 40 MS/s | 640 MB/s total | One adapter on each built-in USB 3 port; 320 MB/s per port | ~24 MiB | ~3–4 core-equivalents | **Bandwidth-feasible; CPU-tight.** Little headroom remains for UI, display and OS. |
| 4 × 20 MS/s | 640 MB/s total | Two powered USB 3 hubs, two adapters per port; ~320 MB/s per upstream port | ~16 MiB | ~3–4 core-equivalents | **Bandwidth-plausible; CPU-borderline.** Hub scheduling, power and real-time processing must be measured. |
| 4 × 40 MS/s | 1,280 MB/s total | Two built-in USB 3 ports would each need ~640 MB/s | ~48 MiB | >4 core-equivalents | **Not feasible on the built-in ports.** Each port would exceed the 500 MB/s theoretical payload ceiling, before overhead; CPU is also insufficiently provisioned. |

Notes:
- A USB 3 hub shares its upstream port's bandwidth. Four 20 MS/s streams on two hubs use about 320 MB/s per upstream port, which is plausible but not guaranteed.
- Two 40 MS/s streams should be connected directly to separate USB 3 ports, not to the same hub.
- A PCIe 2.0 x1 USB 3 host controller could theoretically add one more 5 Gbps uplink, but it does not make four 40 MS/s streams fit on the Pi 5. A PCIe x1 link itself is only 5 Gbps raw.
- USB 2 can carry the 5 MS/s / 40 MB/s mode, but not 20 or 40 MS/s. This low-rate mode is not equivalent to the full 40 MS/s video stream.

### CPU estimate and measurement plan

Each `Radio` instance has separate DSP and decoder threads; USB/libusb event handling, status and display add overhead. Four receivers therefore mean at least eight processing threads plus I/O and UI threads on four CPU cores. The front-end sample processing scales approximately with sample rate, while each additional receiver adds per-instance decoder, queue and thread overhead.

The estimate above is deliberately conservative:
- 1 × 40 MS/s should be the first target.
- 2 × 40 MS/s will engage most of the four cores.
- 4 × 20 MS/s has the same aggregate sample rate as 2 × 40 MS/s, but four decoders and four independent queues increase fixed overhead.
- 4 × 40 MS/s is beyond both the built-in USB bandwidth and likely CPU capacity.

Use `kp_replay`'s CPU-time-per-second-of-IQ report for the DSP-only baseline, then `kp_sim` or the eventual multi-adapter runtime for real-time load. Record per-stream DSP load, decoder load, `queue_dropped`, `decode_dropped`, `late_busy`, stream restarts and missed banks. Do not infer a 4-receiver CPU budget from a single-thread replay number alone.

### RAM assessment

The transfer rings are approximately 12 MiB per 40 MS/s receiver or 4 MiB per 20 MS/s receiver. Even four 40 MS/s rings are about 48 MiB, before frame queues. The Pi 5's 17 GB/s memory bandwidth is far above the raw 1.28 GB/s total of four 40 MS/s streams, so memory bandwidth itself is not the first bottleneck.

**2 GB is adequate for a headless single- or dual-receiver prototype.** It is likely still workable for four streams from a raw-buffer perspective, but a desktop compositor, UI, logs, GPU allocations and extra processes reduce headroom. A 4 GB board is the safer multi-receiver development target; it does not solve USB or CPU limits.

## 4. Power and thermal budget

Raspberry Pi's official documentation states:
- With a 5 V / 5 A supply, the USB peripheral current limit can rise to **1.6 A total**.
- With a 5 V / 3 A supply, the peripheral limit is restricted to **600 mA**.
- The peripheral budget is shared between USB ports and the fan header.

The exact current draw of the chosen RTL8812BU adapters has not been measured. Two or more adapters may exceed the board's shared USB current budget, especially during RF transmit or high-power FEM operation. Use powered USB 3 hubs for multi-adapter tests and verify their upstream power isolation; do not rely on the Pi's ports to power four adapters.

Raspberry Pi's thermal guidance reports that a sustained heavy CPU load can cause thermal throttling after roughly 200–300 seconds without active cooling. The official Active Cooler fan turns on at 60 °C, increases at 67.5 °C and reaches full speed at 75 °C. For continuous 40 MS/s DSP, use an active cooler or equivalent heatsink/fan and log throttling during a 30-minute soak.

Sources:
- [Raspberry Pi power and USB current limits](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html)
- [Raspberry Pi 5 heating and cooling](https://www.raspberrypi.com/news/heating-and-cooling-raspberry-pi-5/)
- [Official Active Cooler](https://www.raspberrypi.com/products/active-cooler/)

## 5. Portability boundary: what is reusable and what is Android-specific

### Reusable native layers

- `fpvdroid_dsp`: C++20 DSP and analog video decode; no Android API dependency.
- `hdz_dsp`: separate C++ HDZero decoder.
- `fpvdroid_radio`: scan/watch, recording, bank queues, frame gate and status. The Linux desktop build already links wifi-sdr/devourer/libusb.
- `wifi-sdr` / `devourer` / `libusb`: Linux userspace USB acquisition is already present. The pinned wifi-sdr repository includes a udev rule and a kernel-driver guard script.
- `native/dsp/vec.h` uses compiler vector extensions rather than x86-only intrinsics; its own comment identifies NEON on ARM phones. AArch64 GCC/Clang can compile this path.
- `native/radio/thread_placement.cpp` uses Linux affinity APIs and reads CPU capacity/max frequency. On Pi 5's four homogeneous A76 cores it finds no distinct “fast” core set and leaves affinity to the OS. Its `nice -10` request is best-effort and may be refused for an ordinary user.

### Android-only pieces that need a Linux replacement

- Kotlin Activity, Compose/View UI, Android lifecycle and Android USB permission flow.
- `UsbLink.kt` obtains `UsbDeviceConnection` and passes its file descriptor to JNI. Linux should use libusb device enumeration/open and udev permissions instead.
- `native/jni/fpvdroid_jni.cpp` exports JNI functions and obtains an `ANativeWindow` from an Android `Surface`.
- Android-specific display timing/front-buffer code is included only in the Android renderer build.
- The native GLES3 video renderer is reusable in principle, but the current desktop `kp_render` target is off-screen; it is not a complete live Linux window/surface backend.

### Existing Linux capture path

The non-Android CMake build already produces `kp_live`, `kp_sim`, `kp_replay` and `kp_gen`. `kp_live` opens the adapter through the Linux libusb path; the wifi-sdr udev rule and kernel-driver guard are already in the submodule. This means the first Pi milestone does not require porting the Android USB layer.

A practical proof-of-concept is:
1. Build and run `kp_live` headlessly on Raspberry Pi OS.
2. Use `kp_live --frames` to emit raw RGBX frames to stdout and pipe them to `ffplay` for a temporary display.
3. Replace that diagnostic pipe with a native EGL/GLES window surface on KMS/DRM, Wayland or SDL2. Reuse the GLES3 renderer; replace the Android `Surface`/JNI lifecycle and display-timing hooks.

The Pi 5's VideoCore VII GLES 3.1 support matches the renderer's GLES3 API requirement. The HDMI display is not the limiting resource for a 720-class analog video frame.

## 6. Build portability

- `native/CMakeLists.txt` has an explicit non-Android desktop build and the desktop tools/tests. `scripts/build-desktop.sh` is the current Linux build entry point.
- The desktop build needs the pinned submodules, CMake/Ninja, pkg-config, libusb, threads, and MIPS binutils to assemble the adapter's on-chip streamer.
- The Nix shell also includes Android SDK/NDK, JDK and Gradle. Those Android packages are not needed for a Pi native host and may not be available as native AArch64 binaries in the same form. A small native-only shell or Raspberry Pi OS packages may be cleaner for the Pi target.
- The C++ vector code is architecture-neutral at source level and maps to NEON on AArch64; the actual Pi GCC/Clang build still needs to be run.
- No Linux live-window UI is currently built by the project. The existing `kp_render` is conditional on EGL/GLES development libraries and renders off-screen.

## 7. Staged implementation milestones

| Stage | Goal | Exit evidence |
|---|---|---|
| 0 — native host smoke | Raspberry Pi OS 64-bit; build `kp_live`; one known RTL8812BU adapter on USB 3; run 40 MS/s headless for 30 minutes. | No persistent stream faults, bank/queue drops within agreed limit, stable 40 MS/s, CPU/RSS/temp/throttle logs. |
| 1 — single receiver decode | Run `kp_live --watch` with the known test signal; capture raw RGBX frames. | Stable analog lock, correct PAL/NTSC, continuous frames and no growing queues. |
| 2 — temporary display | Pipe raw RGBX frames to `ffplay`. | End-to-end picture visible; measure the extra process/copy latency as a diagnostic only. |
| 3 — native Linux display | Add EGL/GLES window backend on KMS/DRM or Wayland/SDL2; reuse `video_renderer.cpp`. | Fullscreen live display, no Android dependencies in the Linux executable, frame-present timestamps. |
| 4 — two receivers | After RT-001 multi-adapter runtime exists, connect one receiver per built-in USB 3 port. | Both 40 MS/s streams sustained simultaneously; no bank loss, bounded CPU load, powered-hub/current plan validated. |
| 5 — four receivers | Only after stage 4 is stable; evaluate two powered USB 3 hubs and 20 MS/s per receiver. | Four independent streams at target rate; measured CPU/USB headroom. Do not target four 40 MS/s streams on the two built-in ports. |
| 6 — thermal/power soak | 30–60 minute run at the intended receiver count and display mode. | No throttling, brownout, USB reset or unbounded memory growth; record ambient temperature, fan, PSU and adapter models. |

The current `Radio` class explicitly owns one `std::unique_ptr<wsdr::Receiver>`. Multi-adapter runtime is a separate task assigned to Codex (RT-001); this report does not propose or implement that architecture.

## 8. Resource budget summary

| Resource | 1 × 40 MS/s | 2 × 40 MS/s | 4 × 20 MS/s | 4 × 40 MS/s |
|---|---:|---:|---:|---:|
| Raw USB payload | 320 MB/s | 640 MB/s | 640 MB/s | 1,280 MB/s |
| Built-in USB topology | 1 USB3 port | 2 USB3 ports | 2 USB3 ports + 2 powered hubs | 2 USB3 ports insufficient |
| Posted transfer buffers | ~12 MiB | ~24 MiB | ~16 MiB | ~48 MiB |
| CPU planning range | 1.5–2 cores | 3–4 cores | 3–4 cores | >4 cores |
| 2 GB RAM | Comfortable | Likely adequate | Likely adequate but less OS/UI headroom | Memory alone is not the blocker |
| Cooling/power | Active cooling recommended | Active cooling + powered USB plan | Active cooling + powered hubs | Not recommended/unsupported by built-in I/O |

All CPU numbers are estimates, not measured performance. They assume independent DSP/decoder work per receiver and near-linear scaling with sample rate. The Pi 5 must be benchmarked before declaring a supported receiver count.

## 9. Code references

- [Native CMake targets and platform conditionals](../../../native/CMakeLists.txt)
- [Radio class and single-receiver ownership](../../../native/radio/radio.h)
- [Radio transfer depth and watch pipeline](../../../native/radio/radio.cpp)
- [Linux CPU affinity / priority handling](../../../native/radio/thread_placement.cpp)
- [AArch64-friendly compiler vector types](../../../native/dsp/vec.h)
- [GLES3 video renderer](../../../native/render/video_renderer.cpp)
- [Android JNI / Surface boundary](../../../native/jni/fpvdroid_jni.cpp)
- [Desktop live receiver tool](../../../native/tools/kp_live.cpp)
- [Desktop build script](../../../scripts/build-desktop.sh)
- [Nix development shell](../../../shell.nix)
- [wifi-sdr stream bank format](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/src/stream88xx.h)
- [wifi-sdr 16 KiB libusb transfer buffers](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/src/bulkin88xx.h)
- [wifi-sdr USB rate and two-path capability](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/src/receiver.cpp)
- [Raspberry Pi 5 USB power budget](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html)
- [Raspberry Pi 5 thermal guidance](https://www.raspberrypi.com/news/heating-and-cooling-raspberry-pi-5/)

## 10. Handoff and limits

- **Branch:** `reviewer/host-001`
- **Deliverable:** `agents/chatgpt-reviewer/results/001-rpi5-host-portability.md`
- No code, build scripts, UI, submodule pins or hardware configuration changed.
- No Raspberry Pi 5 was available; no compile, CPU benchmark, USB throughput, power draw or thermal soak was run.
- Multi-adapter runtime is not implemented in the current `Radio` class and remains with RT-001.
- The 4×20 MS/s case is a bandwidth estimate, not a demonstrated configuration; powered hub topology, scheduling and CPU must be measured.
