# SDR-FPV development plan

Transferred from the former planning repository [Piroman1200/SDR-FPV](https://github.com/Piroman1200/SDR-FPV). This repository is now the primary project repository and retains the complete fpvDROID fork and Git history.

## Objective
Evolve fpvDROID into a low-latency, resource-efficient analog FPV receiver platform. Preserve the existing single-receiver path first; investigate host portability and multi-receiver adaptive video fusion only after reproducible single-receiver measurements.

Priorities:
1. Preserve and understand the upstream single-receiver functionality.
2. Reliable USB acquisition, stream recovery and diagnostics.
3. Low-latency analog FM demodulation, sync recovery, PAL/NTSC decoding and rendering.
4. Reproducible replay tests and performance measurements.
5. Two-receiver diversity/fusion experiments.
6. Four-receiver scaling only if two-receiver evidence justifies it.

## Baseline
- Parent: [Auburn/fpvDROID](https://github.com/Auburn/fpvDROID)
- Fork point: `main` at `565a8b6ad10153a449c812ff7667cf59475958c5` (2026-12-09)
- Upstream lineage: [gilankpam/kepyur](https://github.com/gilankpam/kepyur)
- Related projects identified upstream: [scerstt/PlayRX](https://github.com/scerstt/PlayRX), [gilankpam/wifi-sdr](https://github.com/gilankpam/wifi-sdr) (upstream [snokvist/wifi-sdr](https://github.com/snokvist/wifi-sdr)), [OpenIPC/devourer](https://github.com/OpenIPC/devourer), [hd-zero/hdzero-goggle](https://github.com/hd-zero/hdzero-goggle).

The current fork already contains the Android app, native DSP/radio code, tests, build scripts, web target and submodules. Do not re-import or replace this source tree.

## Intended evolution

### Single receiver
Map RTL8812BU discovery, USB permissions, stream setup, sample-rate changes, buffering, restart and error handling. Trace raw IQ through acquisition, FM demodulation, sync detection, colour decoding, filtering and rendering. Record CPU use, USB throughput, dropped blocks, restarts and glass-to-screen latency using a repeatable method.

### Host portability
Investigate whether the native DSP/radio core can be separated from Android-specific USB, JNI, threading and rendering dependencies. Windows/Linux desktop support is a research target, not an assumed capability. Identify required interfaces and build dependencies before implementation.

### Multiple receivers
The original planning target was 2- and 4-dongle configurations, including adaptive selection and possible line/pixel-level fusion. Start with independent receiver selection/diversity and quantify whether line-level fusion is feasible.

**RF/clock constraint:** ordinary RTL8812BU dongles are not automatically phase-coherent. Independent RF oscillators, sample clocks, tuning offsets, gain paths and USB buffering create alignment problems. Do not claim coherent IQ combining unless clock/phase synchronization is demonstrated. Evaluate decoded-video-domain approaches separately from IQ-domain combining.

## Hardware context
Previously considered hardware includes COMFAST CF-924AC V2 and adapters identified as BL-M8812EU. Exact board revision, chipset, USB VID:PID, RF path and driver support must be verified for each physical unit. Earlier analogue video experiments included RCA-to-HDMI converters that displayed a blue screen during receiver switching, and mini-DVR pass-through that appeared to remove the blue screen but introduced latency. ADV7180 and TVP5150 were considered as possible analogue video decoder ICs. Treat these as research leads, not validated design decisions.

Start with the existing fpvDROID-supported RTL8812BU path before introducing alternative RF or video-decoder hardware.

## Milestones
1. Baseline audit: source modules, dependencies, supported hardware and exact provenance.
2. Single-receiver instrumentation: stable stream and repeatable latency/CPU/USB measurements.
3. Replay/regression: deterministic tests without live RF.
4. Portable-core feasibility: identify Android-specific dependencies and a minimal host abstraction.
5. Two-receiver prototype: measure alignment, drift, channel offset, switching/fusion quality, USB bandwidth and latency.
6. Four-receiver decision: proceed only if measured two-receiver results justify added complexity.

## Measurement requirements
Report device model/revision, USB VID:PID, host/device, OS/kernel, driver/firmware, sample rate, channel/bandwidth, test signal and RF conditions. Measure dropped blocks/restarts, USB throughput, CPU/memory, decoder lock/recovery, PAL/NTSC behaviour, end-to-end latency (method, frame rate and uncertainty), and multi-receiver alignment/drift where applicable.

Separate VERIFIED FACTS, MEASURED RESULTS, ASSUMPTIONS and UNKNOWNs.

## Safety
This is receiver research, not flight-qualified equipment. Validate on a bench and in controlled ground tests before flight use. Follow applicable RF, aviation and local safety requirements.
