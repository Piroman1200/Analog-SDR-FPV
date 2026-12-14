# Pipeline architecture, performance profiles and observability

## Purpose

This document defines the software boundaries and the measurements used to improve latency and picture quality without regressing the inherited fpvDROID receive path. It describes software behaviour; it is not evidence of physical hardware acceptance.

## Pipeline boundaries

The live analog path is:

1. **USB receiver / stream callback** — wifi-sdr receives a bank and calls `Radio::on_bank`.
2. **Bounded bank queue** — the callback copies the bank into the queue; DSP consumes it asynchronously.
3. **RF/DSP processing** — path unpacking, gain observation, optional antenna processing, blind-spot repair, FM demodulation.
4. **Bounded decode queue** — demodulated blocks are handed to the decoder worker.
5. **Video decoder** — synchronization, line/field timing, colour and picture reconstruction.
6. **Optional Fusion** — independently decoded A/B rows are paired, registered and selected/fused by the bounded Fusion runtime.
7. **Frame gate / renderer** — invalid/torn frames are rejected; complete frames or decoded strips are sent to the Android surface.
8. **Display timing** — the renderer's timing API reports queued/expected/shown observations where the display exposes them.

The native code remains split by responsibility: `native/dsp` owns DSP and decoder primitives, `native/radio` owns acquisition and runtime orchestration, `native/render` owns presentation, JNI is the Android boundary, and Kotlin owns settings, lifecycle and presentation of status. Keep new algorithm state in the narrowest owning module; avoid making Android UI types dependencies of DSP or radio code.

## Queue and concurrency rules

- The USB callback copies and enqueues; it must not perform DSP, decoding, rendering or blocking waits.
- Producer/consumer queues remain bounded. Overflow is counted and visible; never silently grow a queue to hide a throughput problem.
- Decoder instances own their synchronization and flywheel state. Fusion receives completed rows, not shared decoder state.
- Receiver restart, retune and decoder-generation changes invalidate stale queued observations.
- Do not hold the bank-queue lock while acquiring the radio state lock. Status reads take a short queue-depth snapshot before taking the state lock.
- A performance preset may change processing/presentation settings, but must not change RF tuning, antenna topology, gain ownership or decoder correctness rules.

## Quality / latency profiles

The Picture tab exposes four choices:

| Profile | Comb filter | Smooth lines | Vsync / strip presentation |
|---|---:|---:|---|
| Quality | On | On | Vsync on; complete-frame presentation |
| Balanced | On | On | Vsync off; decoded strips as available |
| Low latency | Off | Off | Vsync off; decoded strips as available |
| Custom | User controlled | User controlled | User controlled |

The profile is a preset over existing controls, not a new decoder mode. Individual control changes switch the selector to Custom. The selected values remain persisted using the existing settings mechanism. Quality and latency are trade-offs, not universal rankings: device load, refresh rate, video standard and RF quality affect the result.

## Whole-pipeline telemetry

The Signal tab reports separate DSP and decoder load, drop categories, video lock/frame observations, Fusion health, display timing, and native stage timing when available.

The native `pipeline` status object reports cumulative measurements since the adapter was opened:

| Field | Definition |
|---|---|
| `bank_queue_depth/capacity` | Snapshot of the bounded USB-to-DSP bank queue |
| `decode_queue_depth/capacity` | Snapshot of the bounded DSP-to-decoder queue |
| `usb_callback_copy` | Host callback duration from callback entry through bank copy/enqueue |
| `dsp_queue_wait` | Time from host enqueue timestamp to DSP worker dequeue |
| `dsp_bank_processing` | Time spent handling a dequeued bank, including mode setup and its active processing path |
| `decode_queue_wait` | Time from demodulated block insertion to decoder-worker dequeue |
| `decoder_block_processing` | Time spent decoding a demodulated block and draining ready Fusion rows |

Each stage has a sample count, arithmetic average, approximate p50/p95/p99 and maximum in microseconds. Percentiles use a fixed-memory logarithmic histogram and are bucket upper bounds, so treat them as coarse diagnostic estimates rather than high-resolution timing distributions. These are cumulative host-side measurements since open, not rolling-window percentiles. They do not include USB wire time before the callback, camera/transmitter delay, RF propagation, physical panel scanout or all compositor scheduling. The existing display timing / optical measurement APIs remain separate and must retain their timestamp-source labels.

Do not infer missing measurements as zero-cost stages. A field absent on older native builds is optional in Android parsing. Use the stage metrics to locate bottlenecks, then use controlled replay or physical measurement to establish whether a change improved end-to-end behaviour.

## Validation strategy

- Native CMake/CTest validates hardware-free DSP, decoder, Fusion, lifecycle and regression behaviour.
- ASan/UBSan runs the complete registered native test suite.
- Synthetic PAL/NTSC IQ replay checks deterministic acquisition, lock and output.
- Android unit/scenario tests validate settings, persistence, lifecycle and status parsing.
- Benchmarks should record device/host, commit, compiler/build mode, video standard, sample rate, test fixture, CPU/memory conditions, queue drops and run duration. Compare medians and tail distributions across repeated runs; do not make a release decision from one sample.
- Physical RTL8812BU, camera, RF and display acceptance remains a separate required gate for hardware-dependent claims. CI and synthetic replay do not satisfy it.

## PR and issue status discipline

Use one status label and one type label where the repository has the corresponding labels:

- Status: `status: partial`, `status: complete`, `status: blocked`, `status: hardware-required`, `status: ready-for-review`, `status: suspended`.
- Type: `type: implementation`, `type: integration`, `type: validation`, `type: documentation`, `type: performance`, `type: regression`.

Every implementation PR should identify its exact base/head, finite feature checklist, regression coverage, relevant platform impact, validation commands and remaining hardware-only gates. Integration PRs must list exact source PR heads. Validation PRs must distinguish software checks from physical acceptance. Keep PRs focused and do not merge drafts or unreviewed changes.

## Release gate

A software change is complete only when its agreed feature checklist is implemented, integrated and tested on the final exact commit. Hardware-dependent capabilities remain unaccepted until the target adapter/device test evidence is attached and independently reviewed. A passing build is not equivalent to release readiness.
