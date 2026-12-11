# UP-002 follow-up — single-USB dual-CVBS bridge feasibility

- **Task:** #6 (UP-002)
- **Owner:** ChatGPT Orchestrator
- **Status:** CONDITIONAL / hardware-interface unverified
- **Date:** 2026-12-10
- **Target:** Android, one host-facing USB device, two independent analog receiver video sources
- **Prior evidence:** merged PR #28 (multi-receiver architecture) and PR #41 (RTL8812BU dual-source NO-GO)

## 1. Decision

The existing RTL8812BU acquisition device remains a **NO-GO** for two independently tunable analog video sources. Its two RF receive paths must not be reinterpreted as two independent tuners or decoded-video channels; see the hardware audit in PR #41.

A different topology is plausible:

`2 × analog 5.8 GHz receiver module → 2 × CVBS → dual-channel video capture bridge → 1 × USB device → Android`

However, public evidence found so far does **not** establish that a candidate low-cost bridge exposes two independent, simultaneously readable video streams to one Android USB host. Several product pages use “dual channel” to describe two inputs while leaving the USB stream topology ambiguous. This is the decisive unresolved point.

**Recommendation:** do not buy a candidate on the basis of “2-channel”, “UVC”, or “Android compatible” marketing alone. Obtain USB descriptors and a simultaneous two-stream demonstration from the vendor, or buy only with a return path and run the acceptance test below.

## 2. Candidate evidence

### 2.1 Brandoo C2U2 — strongest documented low-cost candidate, still ambiguous

The vendor page specifies:
- two CVBS inputs;
- one USB-C video output;
- PAL/NTSC input;
- UVC/UAC;
- MJPEG output;
- advertised Android/Linux/Windows/macOS support;
- selectable resolutions including 720×576 and 720×480.

Source: [Brandoo C2U2 product page](https://www.bus-dvr.com/2-inputs-cvbs-to-usb-graber-video-capture-model-c2u2-xp.html).

The same page says capture software displays both channels and can switch either channel to full screen. It does **not** publish:
- USB VID:PID or chipset;
- USB configuration/interface descriptors;
- whether there are two independent UVC VideoStreaming interfaces;
- whether both streams can be opened and delivered concurrently;
- whether the device internally multiplexes, switches, or composes the two inputs;
- per-channel timestamps, frame sequence, or latency.

Thus C2U2 is a **candidate for vendor qualification**, not a verified dual-stream bridge. One USB output plus two CVBS inputs is not enough to prove the required interface.

A third-party manual claims simultaneous capture, but it is not sufficient to resolve the missing USB descriptor/interface details. Treat that claim as supporting evidence only, not a verified hardware fact.

### 2.2 KENVS AV2USB V2.0 — promising claim, weaker evidence

A [December 2025 demonstration](https://www.youtube.com/watch?v=dEsEtzO6eVg) describes two CVBS inputs and claims that the device appears to a phone/PC as two cameras. This is closer to the required interface than a single composed output.

Limitations:
- the available evidence is a demonstration/video description, not a vendor datasheet or USB descriptor dump;
- no VID:PID, capture chipset, interface topology, simultaneous stream formats, bandwidth or measured latency are documented;
- “appears as two cameras” must be verified at the USB/UVC level and on the target Android device.

Treat it as a **high-priority sample to request or test**, not as a validated recommendation.

### 2.3 INOGENI SHARE2 — proves the general bridge class, not the desired low-cost interface

The manufacturer manual describes two simultaneous video inputs converted into one USB 3.0 stream, with CVBS among the supported source types. It is UVC-compatible and can capture two sources simultaneously.

Source: [INOGENI SHARE2 user guide](https://inogeni.com/documents/pdf/INOGENI-SHARE2-User-Guide-V-1-7.pdf).

This validates that a dual-input-to-single-USB bridge architecture exists. But its documented USB output is a **single composed/program stream**, not two independent decoded video streams exposed to the host. A PIP/side-by-side composite would throw away source independence and make downstream pixel-region selection operate on an already-combined image. It is therefore not a suitable reference implementation for our selector, unless a different output mode exposing both inputs independently is demonstrated.

## 3. Android software implications

The Google Play listing for [USB Dual Camera](https://play.google.com/store/apps/details?id=com.shenyaocn.android.usbdualcamera) documents simultaneous use of two UVC cameras and says MJPEG/H.264-class formats are required when two cameras are used together. It also explicitly describes connecting two separate USB UVC devices.

This is useful evidence that Android userspace capture of two UVC sources is possible in principle. It does **not** prove that the app can open two VideoStreaming interfaces belonging to one physical composite USB device, nor does it provide an API contract for our application. Its driver is userspace/app-specific; Android's generic USB host permission model still requires our app to enumerate and claim the correct interfaces itself.

For the target design, Android must see one physical USB device while the application opens two independent stream interfaces/endpoints (or another documented dual-stream transport). Two camera nodes in a PC application or a vendor app's channel selector are not sufficient evidence.

## 4. USB bandwidth sanity check

Uncompressed YUY2 4:2:2 at native SD dimensions is already demanding:

| Stream | Payload |
|---|---:|
| 720×576 × 25 fps × 2 bytes/pixel | 20.736 MB/s (165.9 Mbit/s) |
| Two PAL streams | 41.472 MB/s (331.8 Mbit/s) |
| 720×480 × 30 fps × 2 bytes/pixel | 20.736 MB/s (165.9 Mbit/s) |
| Two NTSC streams | 41.472 MB/s (331.8 Mbit/s) |

These are image payloads only; they exclude USB/UVC framing and scheduling overhead. Two uncompressed streams are therefore a poor assumption for a USB 2.0 bridge, even though the arithmetic is below the nominal 480 Mbit/s signaling rate. MJPEG is the likely transport for a compact USB 2.0 design, but its compression latency, frame buffering, variable bitrate and Android decode cost must be measured. A USB 3.x bridge gives more headroom but increases device, power and Android OTG requirements.

The C2U2 vendor page advertises MJPEG, but does not state the USB speed or per-channel stream topology. Do not infer either from its advertised maximum output resolution.

## 5. Required acceptance test before selecting hardware

A candidate passes only if all of the following are demonstrated on the target Android phone/tablet and one USB connection:

1. **Physical enumeration:** one USB device with recorded VID:PID, descriptors, USB speed, power draw and interface/endpoint map.
2. **Two independent streams:** two distinct CVBS sources are captured concurrently. Each stream has its own frame sequence/timestamps and can be consumed independently by our app. A source selector, PIP, side-by-side image or sequential channel switching fails this gate.
3. **Independent standards:** PAL on one input and NTSC on the other are either supported concurrently or the limitation is explicitly recorded. Test same-standard and mixed-standard inputs.
4. **No hidden muxing:** remove or disturb one input while the other continues without stream restart, frame freeze or source identity swap.
5. **Format and bandwidth:** record negotiated UVC format, dimensions, frame rate, payload/bitrate and dropped-frame counts for both streams over a sustained run.
6. **Latency:** measure input-to-callback latency and jitter per channel with a common optical/electrical event; report median, p95, maximum and uncertainty. Vendor “low latency” claims are not acceptance evidence.
7. **Power/thermal:** measure bus draw and temperature during simultaneous capture; verify stable operation from the intended Android OTG/power arrangement.
8. **Decoder isolation:** feed the two captured streams into separate decoder instances. A sync loss/reacquisition on one must not perturb the other.

Capture and preserve:
- `lsusb -v` / USB descriptor dump from Linux or equivalent Android `UsbDevice` interface/endpoint inventory;
- negotiated UVC format and frame interval for each stream;
- short raw recordings from both channels;
- frame sequence/timestamp logs and dropped-frame counters;
- power and latency measurements.

## 6. Proposed prototype sequence

1. Ask Brandoo and KENVS for the USB VID:PID, chipset, USB 2.0/3.x speed, full UVC descriptor dump, and confirmation that both inputs are simultaneously available as two independent streams on one USB device.
2. Prefer a returnable sample of the candidate that can provide two concurrent streams. Do not select by advertised “1080p” output; the source is SD CVBS and the required property is independent low-latency channels.
3. First test on a Linux host with `v4l2-ctl`/UVC tooling to establish the interface and stream behaviour; then repeat on Android with our own USB-host capture code. A PC application showing two selectable channels is not sufficient.
4. If the device exposes only one composed/switchable stream, reject it for pixel-region fusion. It may still be useful for monitoring, but not for independent decoder pipelines.
5. Only after two independent streams pass, connect each to a separate decoder and implement bounded completed-line queues, registration and the existing hard RGBX region selector.

## 7. Status and limits

- RTL8812BU dual-independent-source assumption: **NO-GO**, supported by merged PR #41.
- Two-CVBS-input / one-USB bridge class: **technically plausible**.
- Brandoo C2U2 independent simultaneous UVC streams: **unverified**.
- KENVS AV2USB V2.0 independent simultaneous UVC streams: **unverified, promising secondary lead**.
- Android single-device / two-stream interface: **not demonstrated**.
- End-to-end latency, power, dropped-frame and mixed PAL/NTSC behaviour: **not measured**.

No purchase recommendation, hardware pass, Android integration or RF test is claimed. This report narrows the next experiment to a descriptor-level and simultaneous-stream qualification of a dual-CVBS bridge.
