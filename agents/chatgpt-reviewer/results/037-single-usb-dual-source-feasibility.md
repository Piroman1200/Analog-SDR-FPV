# HW-001 — Single-USB-device, two-independent-source feasibility

- **Status:** COMPLETE — architecture-level feasibility; physical hardware validation remains open.
- **Scope:** Determine whether the existing RTL8812BU raw-IQ dongle can expose two independent analog FPV receiver streams through one USB connection, and identify the viable topology if not.
- **Decision:** **NO-GO for two independent RF/video sources using one RTL8812BU dongle.** The chip exposes two receive chains for 2T2R WLAN/MIMO operation, not two documented independently tunable RF receivers. Treat A/B as two spatial receive paths for the same tuned RF channel, not independent FPV channels.
- **Important boundary:** This is a conclusion about the documented RTL8812BU architecture and the pinned wifi-sdr capture path. It is not a claim that no custom single-USB dual-receiver product can be built.

## 1. What the RTL8812BU actually provides

Realtek's product description identifies RTL8812BU-CG as a single-chip 802.11ac 2-stream WLAN controller with a 2T2R-capable baseband and USB 3.0 host interface. The available RTL8812BU datasheet describes:
- two transmit and two receive paths;
- OFDM receive diversity / maximal-ratio combining (MRC) using up to two receive paths;
- hardware antenna diversity;
- one WLAN 2.4/5 GHz transceiver and a common baseband/PHY;
- two RF receive I/Q converter paths feeding that baseband.

The published material does **not** document two independently programmable RF synthesizers, two independently tunable channels, two separate baseband demodulators, or two independent USB IQ streams. Its stated 2T2R/MIMO and receive-diversity functions are consistent with two spatial observations of the same WLAN channel, not two unrelated receivers.

Primary references:
- Realtek RTL8812BU product page: https://www.realtek.com/Product/Index?cate_id=194&id=576
- RTL8812BU datasheet (2T2R and MRC feature summary): https://atta.szlcsc.com/upload/public/pdf/source/20240508/9617F6CE1803B4AEDDBE17F164A4144D.pdf
- RTL8812BU application diagram (one WLAN transceiver/baseband, two RF/ADC paths): https://datasheet.lcsc.com/datasheet/pdf/d744d80daab848ef8f268473c16f7726.pdf

## 2. What the current raw-IQ capture exposes

The pinned wifi-sdr implementation's README describes RTL8812BU LA-mode capture as two paths, A and B, from the same logic-analyser word (dma_type 4). The paths are available without doubling USB payload. It reports path timing/coherence characteristics dependent on sample rate and capture mode.

Pinned upstream source:
- https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/README.md

This is useful for antenna diversity / spatial processing. It does not create two independently tuned RF channels. A and B should be treated as correlated/coherent receive observations of one selected channel, subject to the documented path delay and mode-specific limitations.

## 3. Why two antenna connectors do not solve the requirement

A 2T2R adapter with two antenna connectors can receive a signal at two spatial locations or polarizations. That can help with fading, multipath, polarization mismatch, and diversity selection/combining.

It does not establish:
- simultaneous reception of two different FPV channels;
- independent channel/frequency tuning per antenna;
- two independent FM demodulators;
- two independently synchronized video decoders.

The two antenna paths are therefore not equivalent to two receiver modules. Feeding two unrelated receiver outputs into the antenna connectors is also invalid: these are RF antenna ports, not composite-video or IQ baseband inputs.

## 4. Feasible topologies

### A. Keep the existing RTL8812BU path

**GO** for one selected RF channel with two spatial antenna paths (A/B), where the goal is diversity/combining of the same transmitted video source.

**NO-GO** for the requested two independent video sources. The existing software path configures one RTL8812BU receiver/tuning context and one IQ stream. Do not describe the two antenna paths as independent receivers.

### B. One USB device containing two independent RF receiver chains

**CONDITIONAL GO as a new hardware design; not available from the current dongle.**

Required functional blocks:
1. Two independently tunable 5.8 GHz RF front ends / tuners.
2. Independent downconversion and ADC/IQ capture paths (or two complete receiver modules with baseband video outputs).
3. Independent clocking/timestamp or a shared clock plus calibrated per-channel delay.
4. A bridge/FPGA/SoC that transports both streams concurrently over one USB 3.x device.
5. A host protocol and Android USB implementation that exposes two independently identified streams to two decoder instances.

The USB device may be one physical enclosure and one USB connection, but internally it must preserve two separate acquisition paths. A single USB descriptor/device does not imply a single tuner or a single data stream; the firmware and endpoint/interface design must explicitly carry both.

### C. Two external analog FPV receiver modules with composite-video outputs

**CONDITIONAL GO as an alternative architecture.**

Each receiver module supplies its own CVBS output. A dual-channel video capture device can digitize both concurrently and expose two independent UVC streams/interfaces through one USB device. This avoids raw-IQ capture and shifts FM demodulation back into the external receiver modules.

Risks and requirements:
- Confirm that the capture silicon/firmware truly supports two concurrent inputs, not merely two selectable inputs.
- Verify Android USB Host/UVC compatibility for the exact device and whether both streams can be opened concurrently.
- Preserve independent frame/line timing and channel identity; don't let the capture device silently multiplex one input at a time.
- Measure end-to-end latency and inter-channel skew. UVC timestamps alone may not represent the analog source timing; calibrate fixed and variable capture delay.
- Confirm CVBS format support (PAL/NTSC) and colour decoding behaviour.

No specific dual-CVBS capture IC or product is endorsed here because no exact candidate was specified or validated.

## 5. Timing and fusion implications

The project must retain two independent decoder flywheels. Each input requires its own:
- sample/frame sequence and discontinuity detection;
- sync/PLL state and line origin;
- field association and line registration;
- input-stream generation/restart handling.

Only decoded, timestamped line/pixel output should enter the fusion stage. The shared USB transport may deliver packets in one queue, but transport order must not be mistaken for common source time. Measure:
- per-source sample/line timestamps;
- capture callback arrival time;
- decoder line-completion time;
- display-present time;
- fixed and variable inter-source skew.

A common USB controller or shared clock can simplify measurement, but neither proves equal path delay. Calibration fixtures should inject a common test signal into both acquisition paths and measure drift, jitter, dropped data, and restart recovery.

## 6. Go/no-go summary

| Requirement | Existing RTL8812BU dongle | New dual-chain single-USB device |
|---|---|---|
| One physical USB connection | Yes | Yes, by design |
| Two antenna receive paths | Yes | Optional |
| Two independently tunable RF channels | Not documented / not exposed by current path | Required |
| Two independent raw-IQ streams | No; current capture exposes A/B spatial paths for one channel | Possible with two RF/ADC paths and a defined transport |
| Two independent CVBS sources | No CVBS input | Possible with dual video capture hardware |
| Independent decoder timing | Not applicable to two sources | Required and must be preserved |
| Evidence of concurrent two-source operation | None | Not yet built or measured |

**Final recommendation:** Keep RTL8812BU for the single-source/two-antenna path only. For Phase 1's two-independent-source objective, do not invest in a second antenna or a second RF cable to the same dongle. First decide between (1) a purpose-built dual-tuner raw-IQ USB device and (2) two external analog receiver modules plus a genuine dual-channel USB video capture device. Then select exact silicon and validate concurrent acquisition on the target Android host before committing to the software interface.

## 7. Validation still required

- No physical RTL8812BU board was modified or instrumented for this report.
- No dual-channel USB capture device was tested.
- No custom dual-tuner bridge exists in the repository at this point.
- USB concurrency, Android driver compatibility, timestamp semantics, power and thermal behaviour remain unverified for any new hardware.
- This report is an architecture feasibility decision, not a component-level design or purchase recommendation.
