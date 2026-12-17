# SDR FPV

> **Origin and development method:** This project is based on **FPVdroid**. It is not a receiver implementation written from scratch. Development is **purely vibe-coded**: the code is created and iterated through natural-language direction to AI coding agents. Treat the implementation as experimental; verify functionality, security, licensing, provenance and performance rather than assuming the code has been professionally engineered or independently validated.

**SDR FPV is an experimental, open-source project for extending and investigating a low-latency, software-defined analog FPV video receiver based on FPVdroid.** The current Android application is branded **fpvDROID**. This repository is the development home for modifications, performance measurements and multi-receiver video-fusion experiments.

## Project goals

- Receive and decode 5.8 GHz analog FPV video using accessible USB SDR/Wi-Fi hardware.
- Keep end-to-end video latency and processing overhead low.
- Make signal quality, decoder state, USB throughput, dropped data, CPU load and memory use observable.
- Improve acquisition and recovery in weak or changing RF conditions.
- Establish repeatable recordings, synthetic fixtures and regression tests before tuning algorithms against live hardware.
- Investigate two- and four-receiver diversity and video-domain fusion only when measurements justify the added complexity.

## Current baseline

The repository contains a working Android receiver inherited from the fpvDROID/kepyur project lineage. It is being used as the baseline for the SDR FPV development work.

| Area | Current state |
|---|---|
| Analog video | Existing NTSC/PAL receive and decode path |
| RF hardware | RTL8812BU USB adapter path |
| Android application | Existing fpvDROID application and native DSP/radio core |
| Spectrum analysis | Existing band sweep and signal display |
| HDZero | Existing experimental/inherited support; not the focus of this project |
| Local noise-based retuning | In development |
| Multi-receiver fusion | Research and prototyping; not yet a supported capability |
| Desktop/host portability | Under investigation |

Do not interpret a roadmap item as a released feature. Hardware support and performance depend on the exact adapter, phone, USB connection and RF environment.

## Hardware starting point

The established baseline is an Android phone connected over USB 3 to an RTL8812BU-based adapter, with a suitable OTG connection.

- The adapter must expose a supported USB identity and work with the project's driver/streaming path.
- USB 3 bandwidth and stability matter; a USB 2 connection can constrain or interrupt reception.
- Adapter board revisions, antenna paths and USB IDs should be recorded when reporting results.
- The current implementation is not a generic receiver for arbitrary Wi-Fi adapters or SDR devices.

See [development notes](docs/development.md) for the currently documented setup and build requirements.

## Development roadmap

### 1. Establish a measurable single-receiver baseline

Trace the complete path from USB IQ acquisition through demodulation, synchronization, video decoding and display. Record dropped blocks, restarts, CPU and memory use, decoder lock/recovery and end-to-end latency.

### 2. Improve analog acquisition and picture quality

Build deterministic tests for video quality and synchronization. Improve frequency selection and recovery without hiding loss of lock or reporting invalid measurements as good reception.

### 3. Explore multiple receivers

Start with independent receivers and measurable antenna selection/diversity. Then assess decoded-line or pixel-domain fusion. Compare picture quality, alignment, drift, USB load, compute cost and added latency.

**Important RF constraint:** ordinary USB receiver dongles are not inherently phase-coherent. Their RF oscillators, sample clocks, tuning offsets, gain paths and USB buffering differ. Coherent IQ combining must not be assumed. Any fusion approach must demonstrate synchronization and measurable benefit.

The detailed priorities, milestone gates and measurement requirements are in the [SDR FPV development plan](docs/sdr-fpv-development-plan.md).

## Build and test

The Android app, native code, web target, test tools and third-party submodules are already part of this repository. Start with:

- [Development and build guide](docs/development.md)
- [Native test and tooling sources](native/tests/)
- [Upstream provenance register](docs/upstream-provenance.md)

Build prerequisites, toolchain configuration, submodule setup and exact commands are maintained in the development guide rather than duplicated here. This keeps the instructions tied to the actual build configuration.

## Git and integration workflow

All feature work is developed on dedicated branches and submitted as focused PRs targeting `main`. **There is no separate testing branch: `main` is the shared integration and testing baseline. PRs are merged after software checks and required independent review so that changes can be tested together on `main`.** Hardware/device validation is recorded and performed after integration; it is not a reason to leave an otherwise merge-ready PR in draft. Integration regressions are fixed through follow-up PRs targeting `main`.

See the [Git and integration workflow](docs/git-workflow.md) for merge gates, draft-status rules and the complete lifecycle.

## Reporting results

Useful bug reports and performance comparisons should include:

- Phone/device model and Android version.
- Adapter model, board revision, USB VID:PID and antenna configuration.
- USB connection type and observed link speed.
- Sample rate, tuned frequency/channel and video standard.
- RF conditions and test transmitter, where known.
- CPU/memory load, dropped blocks, restarts and decoder lock behaviour.
- Latency measurement method, recording frame rate and uncertainty.

Separate **verified facts**, **measured results**, **assumptions** and **unknowns**. A result from a synthetic signal is not evidence of equivalent performance with a live RF transmitter.

## Contributing

Changes should preserve the existing working receive path and include regression tests where practical. Keep performance claims reproducible, document hardware-dependent behaviour, and avoid introducing fusion complexity before a measurable baseline exists.

Third-party code and assets retain their own licenses and notices. Review [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) and [the provenance register](docs/upstream-provenance.md) before adapting or redistributing upstream material.

## License

The project source is licensed under **GNU GPL-2.0-only**. See [LICENSE](LICENSE). Third-party components remain subject to their respective licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
