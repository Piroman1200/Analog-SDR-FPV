# UP-002 — Multi-receiver strategy and feasibility study

- **TASK ID:** UP-002
- **STATUS:** PARTIAL — architecture comparison and first two-receiver experiment defined; actual USB/CPU/clock measurements remain outstanding.
- **Baseline:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **Pinned wifi-sdr:** `third_party/wifi-sdr` at `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`
- **Branch:** `orchestrator/up-002`
- **Scope:** Research/design only. No application source changes and no hardware claims beyond source-backed facts and labelled estimates.

## 1. Recommendation

**Recommended progression:**

1. Keep each receiver fully independent through RF capture, FM demodulation, horizontal sync, vertical sync, field tracking and RGBX line decoding.
2. First implement **decoded whole-source selection** as a safe fallback and baseline.
3. Next implement **completed-line selection** using the FUS-001 line callback and FUS-002 field/row correspondence. This is the lowest-risk useful diversity step after independent decoding.
4. Only then add **horizontal pixel-region selection** within matched lines, using a measured active-video registration transform and FUS-003 quality scoring.
5. Do not attempt coherent IQ combining across independent dongles unless a shared reference clock or measured continuous carrier/sample-clock correction is available.

The target should select complete RGBX pixels from one receiver per small region. Do not average or blend unrelated raw IQ streams or RGB samples simply because their nominal line/field counters match.

## 2. Strategy comparison

| Strategy | What is selected/combined | Synchronisation requirement | Main benefit | Main failure mode | Assessment |
|---|---|---|---|---|---|
| Whole-receiver selection | One receiver's complete decoded frame/field | Same video source and a safe field/frame switch point | Simplest robust diversity; no pixel registration | Switching between different field ages/parity can tear or jump | **First milestone / fallback** |
| IQ best-path selection | One adapter's IQ stream at a time, before decode | RF carrier/tuning continuity; decoder must tolerate stream change | Avoids two decoder outputs | Switching adapters changes LO/sample phase and may force decoder reacquisition | Possible experiment only; not preferred |
| Coherent IQ combining | Phase/time-aligned IQ from multiple adapters | Shared or continuously estimated sample clock, LO frequency and phase; calibrated RF delay | Can improve SNR if truly coherent | Cancellation, beat/phase drift, sample slip, extra resampling and USB load | **NO-GO by default** |
| Decoded frame selection | One complete frame from the best decoder | Standard/frame cadence and bounded frame-age comparison | Independent decoder state; simple quality choice | Frame-age mismatch; one whole frame of switching granularity | **Good baseline** |
| Decoded line/strip selection | One complete line or strip from one decoder | Field association and picture-row correspondence | Finer selection without horizontal pixel registration | Wrong field/row selection; colour seams at line boundaries | **Recommended intermediate step** |
| Pixel-region selection | Complete RGBX pixel regions from different decoded lines | Field/line correspondence plus horizontal active-video registration and colour/level compatibility | Fine-grained diversity while avoiding IQ coherence | Misregistered edges, hue/black-level seams, source chatter | **Target architecture, after gates** |

### Why coherent IQ is not the default

The current `Combiner` combines path A and path B from the same receiver bank. It measures the relative sample lag and coherence of those paths, then combines them or selects the cleaner path. It is not a multi-dongle combiner (`native/radio/radio.cpp:321-343, 636-674`; `native/radio/combine.h` and `native/radio/combine.cpp`).

Separate RTL8812BU dongles should be treated as independent RF/clock systems unless hardware evidence proves otherwise:

- each has its own RF synthesizer/LO and reference oscillator;
- each has its own ADC/sample clock and stream timing;
- USB delivery times are independent and include different transfer scheduling;
- each decoder has its own sample count, line grid, field counter and holdover state.

The exact oscillator tolerances and phase-noise behaviour of the candidate adapter boards are not specified by the current application source and must be measured. A shared host USB clock does not make the RF LOs or ADC clocks phase-coherent.

If two independent IQ streams have a residual carrier offset `Δf`, their relative phase rotates at `2π Δf t`. If their sample rates differ by fractional error `ε`, their sample-time mapping drifts by approximately `ε t`. Even a small offset eventually invalidates a fixed sample lag. A coherent sum can therefore improve one instant and cancel the signal later. No common-LO or shared-sample-clock guarantee is present in the current hardware/API contract.

## 3. Receiver independence and decoder state

The current `Radio` represents one physical adapter, with one `wsdr::Receiver`, one bank queue, one DSP thread, one `FrontEnd` and one decode thread (`native/radio/radio.h:1-4, 235-290`; `native/radio/radio.cpp:88-140`).

For every physical adapter, create an independent `Radio` / `FrontEnd` / `Decoder` instance. Each decoder already owns its own:
- sample counter, hsync/line grid and line period;
- `LineHold` fold and holdover;
- `VertSync` half-line history;
- `FieldRhythm` vertical flywheel;
- field parity, local field origin and stream epoch.

See `native/dsp/video.cpp:132-184, 210-217, 640-705`. Do not share these objects or feed corrections from one decoder into another.

### RF tuning and gain

- Each adapter's `BankMeta` carries its own sample rate, hardware centre and frequency shift; the Radio constructs/tunes its own `FrontEnd` using that shift (`native/radio/radio.cpp:200, 233-254, 517-525`).
- At 40 MS/s, the existing off-centre tuning chooses a hardware centre on the 5 MHz grid to move the video away from the chip's DC point. The same requested VTX frequency can have slightly different residual frequency offsets on different adapters (`native/radio/radio.cpp:206-224, 233-250`).
- Each Radio has its own gain controller and status. Do not force identical gain values: the RF chains, antennas and local fades may differ. Set gain per receiver to avoid clipping while preserving usable sync depth (`native/radio/radio.h:95-110, 125-137`; `native/radio/radio.cpp:558-579`).
- For decoded-pixel fusion, use each decoder's own sync/colour calibration. If colour or black/white levels differ materially, region selection may create visible seams. Any cross-source colour normalisation must be measured and must not corrupt the original single-source output.

## 4. Registration requirements by strategy

### Whole-frame selection

No sub-line registration is required. Each source must still be known to be decoding the same standard and same camera/VTX. Switch only at a safe completed frame/field boundary. Use capture-time age and quality to avoid switching to a stale but momentarily high-RSSI frame.

### Whole-line selection

No pixel-level horizontal registration is required if the entire decoded line is selected. It does require:
- correct field association;
- matching PAL/NTSC standard and parity;
- same field-relative picture row;
- a timestamp/age gate;
- a bounded stale-line policy.

This is the recommended first fusion step after FUS-001.

### Pixel-region selection

In addition to the line requirements, pixel-region selection requires:
- a relative horizontal active-video origin estimate;
- fractional-pixel transform and validated sign;
- drift tracking and uncertainty;
- colour-validity and black/white-level compatibility;
- per-region quality and switching hysteresis;
- fallback to one complete source line if registration is ambiguous.

A nominally equal 720-pixel output width does not mean the active-video grids are phase-aligned. PAL chroma V switching and NTSC subcarrier phase must remain decoder-local; do not align by copying a burst phase or decoder PLL state from another receiver.

## 5. USB, memory and CPU scaling

### Packed IQ payload estimate

The current unpacker reads one 64-bit packed word per complex sample slot (`native/radio/radio.cpp:321-334`). That word contains the packed path data; it is not 8 bytes per antenna path, so dual-path hardware must not cause this payload estimate to be multiplied by two. If this is the sustained payload format for the chosen adapter and stream mode, the raw payload estimate is 8 bytes/sample:

| Sample rate per adapter | One adapter | Two adapters | Four adapters |
|---:|---:|---:|---:|
| 20 MS/s | 160 MB/s | 320 MB/s | 640 MB/s |
| 40 MS/s | 320 MB/s | 640 MB/s | 1,280 MB/s |

These figures are decimal MB/s before USB protocol overhead. They are estimates from the in-memory bank format, not measured bus traffic. Confirm the exact on-wire payload, whether path B is always present, sustained throughput and the actual host-controller topology. Four adapters at 40 MS/s are a high-risk target on a shared USB controller until proven otherwise.

### Posted USB transfers / usbfs memory

The pinned wifi-sdr source documents approximately 16 kB per bulk-IN transfer and a shared kernel usbfs memory limit of 16 MiB by default (`third_party/wifi-sdr/src/receiver.h:52-56`). The current Radio sets 768 posted transfers for a 40 MS/s USB 3 watch (`native/radio/radio.cpp:32-49`).

| Configuration | Approx. posted memory per adapter | Two adapters | Four adapters |
|---|---:|---:|---:|
| 768 transfers × 16 KiB (current 40 MS/s watch depth) | 12 MiB | 24 MiB | 48 MiB |
| 256 transfers × 16 KiB (default at ≥20 MS/s) | 4 MiB | 8 MiB | 16 MiB |
| 64 transfers × 16 KiB (lower-rate default) | 1 MiB | 2 MiB | 4 MiB |

These are arithmetic estimates. The pinned `RxSettings::depth` comment specifies 256 transfers at sample rates of at least 20 MS/s (and for the 8812CU); 64 applies to lower-rate / other applicable configurations. In particular, an RTL8812BU at 20 or 40 MS/s uses the 256-transfer default, not 64. The current Radio overrides that default with depth 768 for a 40 MS/s USB 3 watch. That 768-depth choice was measured to reduce USB bank drops on a Pixel 8 Pro at 40 MS/s; reducing it without testing may trade memory use for stream gaps. The Pi 5 experiment must record the actual `usbfs_memory_mb`, URB depth, allocation failures and stream drops.

### Queueing

Each Radio has its own 512-bank queue (about 100 ms at 40 MS/s) and 128-block decode queue (about 26 ms at 40 MS/s). The decode queue drops the oldest block when full and marks the following block as a gap (`native/radio/radio.h:269-283`; `native/radio/decode_queue.h:21-54`).

The queue backlog can therefore scale with the number of adapters. Measure occupancy and age; do not sum nominal capacities and mistake them for normal steady-state latency.

### CPU and threads

Each Radio starts a receiver stream worker plus DSP and decode threads (`native/radio/radio.cpp:127-139`; `third_party/wifi-sdr/src/receiver.h:130-131`). Approximate worker count before fusion/UI threads:

| Adapters | Receiver + DSP + decode workers |
|---:|---:|
| 1 | 3 |
| 2 | 6 |
| 4 | 12 |

CPU cost is expected to grow approximately with the number of independent demodulators/decoders until contention, cache pressure and USB scheduling dominate. This is not a measured linear scaling law. Use the existing per-Radio `_load` / `_dload` and `kp_replay` demod/decode timing as starting instrumentation, then measure on the actual Pi 5.

## 6. Minimum two-receiver experiment

### Hardware setup

- Two independently enumerated RTL8812BU adapters with known VID/PID, board revision and USB port path.
- Same analog FPV source and same channel.
- For timing/alignment phase: split one VTX RF output through a suitable 50 Ω splitter and equal-length/coax paths, with enough attenuation to avoid receiver overload. Record splitter insertion loss, cable lengths and their estimated/electrically measured differential delay; record each receiver's tuned hardware centre and residual frequency offset. These are calibration inputs, not decoder synchronization corrections.
- For diversity phase: move antennas to separate positions/orientations or use a controlled attenuator/fade on one path; do not confuse this RF diversity test with the splitter timing test.
- Connect adapters to recorded Pi 5 USB ports/controller topology. Avoid an unpowered hub; if a hub is used, record model, power and topology.
- Use unique bus/port selection for each adapter. The current public `Radio::open(int fd)` passes bus=-1 and empty port for desktop, while the pinned `wsdr::Receiver::open()` supports bus/port selection (`native/radio/radio.cpp:88-100`; `third_party/wifi-sdr/src/receiver.h:121-131`). The runtime API gap is tracked in RT-001 (#20).

### Run plan

1. **Single-device baselines:** test each adapter alone at 40 MS/s and 20 MS/s. Record bank rate, `mid_drops`, restarts, queue occupancy, decode drops, CPU, `sync_snr`, `lock_recent`, line period and colour status.
2. **Two-device RF split:** open both by stable identity, tune to the same VTX, run independent decoders simultaneously. Capture per-device IQ recordings and metadata for at least 10 minutes per rate mode.
3. **Clock/timestamp characterisation:** compare matched hsync and field observations over time. Estimate relative timestamp offset, drift slope and residual distribution. Do not align by local sample count or local field/line counter.
4. **Decoded-output comparison:** compare matched rows for horizontal phase, active-video origin, luma/black-level offset, chroma hue/saturation and local noise. Do not blend IQ.
5. **Whole-source selection:** select one complete source and switch only at a safe field/frame boundary. Verify no tearing and measure time to fail over.
6. **Line-selection prototype:** after FUS-001/FUS-002 are accepted, select complete decoded lines by matched field/row; if matching is uncertain, output one whole source line.
7. **Controlled fade:** reduce one receiver's RF level or introduce attenuation while leaving the other stable. Confirm the selector changes to the better decoded source without disturbing its decoder.
8. **Failure isolation:** unplug or stop one adapter, force a stream restart and force queue pressure. Verify the other receiver's stream and decoder remain unaffected.
9. **Sustained run:** repeat the best configuration for at least 30 minutes to reveal thermal/USB/queue instability.

### Initial pass/fail gates

These are proposed engineering gates for the first two-adapter prototype, not measured capabilities:

| Area | Pass condition | Fail condition |
|---|---|---|
| Device identity | Both streams remain bound to the intended USB bus/port IDs | Device swap or ambiguous enumeration |
| USB stream | No unplanned receiver restarts or unexplained bank sequence gaps during a 10-minute steady run | Any repeated restart, mid-transfer drop or growing bank backlog |
| Decode | Zero decode-queue drops during the steady test; each decoder remains locked on the stable RF split | Repeated queue drops, loss/reacquisition or field-rate instability |
| Sync quality | Both decoders maintain stable PAL/NTSC detection and high recent lock fraction on the clean split | Persistent lock degradation or different standards for the same source |
| Host margin | No sustained CPU saturation; p95 queue occupancy below half capacity and no monotonic growth | Queue approaches capacity or backlog grows with time |
| Registration | After FUS-002 implementation, matched field/row identity remains unambiguous and horizontal residual stays within the validated region-selection error budget | Wrong-row match, epoch-crossing match or residual outside budget |
| Failure isolation | Removing one receiver leaves the other decoder and single-source output running | Healthy receiver resets or blocks on failed receiver |
| Fallback | When no pair is confidently registered, output one valid whole source line/frame | Any unregistered pixel mixing or blank output while a valid source remains |

Numerical image-registration limits and maximum acceptable added latency must be set from synthetic replay patterns and optical measurements, not guessed here. The first experiment can validate the RF split, stream and decoder gates before pixel fusion is implemented.


### Timing-test calibration record

For the RF-split alignment experiment, record splitter model/insertion loss, each coax cable's measured length and estimated or measured differential delay, adapter USB identity, requested VTX frequency, each adapter's hardware centre and residual tuning offset. Keep this calibration record separate from the decoder's per-channel flywheel state. Do not silently absorb cable/splitter delay into decoder line timing or feed registration corrections back into either decoder.

## 7. Data to collect

For each adapter, log:
- stable USB identity, chipset/board revision, port/controller topology and driver/kernel;
- sample rate, hardware centre, residual shift, gain, URB depth and usbfs memory limit;
- `BankMeta.seq`, `gen`, `fs`, timestamps, `mid_drops`, restart count and queue occupancy;
- DSP/decode CPU load, decode queue drops and callback service time;
- decoder standard, line period, field cadence, `lock_recent`, `sync_snr`, `holding`, `colour`, burst error and stream epoch;
- matched line/field observations, estimated relative time offset/drift and residual;
- source-selection transitions, region-switch count, stale-line evictions and fallback reason.

Preserve recordings from both adapters with a shared experiment ID and host steady-clock start marker. Keep RF path, USB identity and decoder identity in the metadata.

## 8. Facts, estimates and assumptions

### Verified source facts

- Current `Radio` is one-adapter-per-instance; the existing two-path combiner uses two paths from one adapter.
- The decoder's horizontal and vertical/field tracking state is instance-local.
- The existing 40 MS/s watch uses URB depth 768; the pinned wifi-sdr source documents about 16 kB per transfer and a shared 16 MiB default usbfs memory limit.
- Each Radio has bounded bank/decode queues and independent stream/decode threads.
- The unpacker consumes 8-byte packed words per sample.

### Estimates

- 160/320 MB/s payload per adapter at 20/40 MS/s if the 8-byte word is the sustained transfer format.
- 4/12 MiB posted transfer memory at depth 256/768.
- 3 worker threads per Radio.
- CPU/USB/memory scale approximately with adapter count before shared-host contention.

### Assumptions / unknowns

- Candidate dongles have independent RF LOs and sample clocks. Treat as independent until measured.
- Actual adapter board oscillator tolerances, phase noise, sample-rate error and RF group delay are unknown.
- The exact sustained USB payload format and Pi 5 controller topology need hardware verification.
- Whether two adapters can sustain 40 MS/s concurrently without lowering URB depth or changing host usbfs settings is unknown.
- Whether pixel-region selection improves the image over whole-line selection has not been measured.

## CONCERNS

- Coherent IQ combining is not credible as the default with independent USB dongles and no shared reference.
- Two 40 MS/s receivers may exceed the documented default usbfs memory limit at current URB depth.
- The packed-word payload estimate puts 2/4-device USB bandwidth under significant pressure; verify actual bus traffic before committing to 4-device support.
- The first prototype should prove two independent streams and independent decoder state before any fusion algorithm is enabled.
- No application build, replay experiment or physical multi-dongle test was run.

## HANDOFF

Reviewer: independently verify the USB transfer and payload estimates, challenge the coherent-IQ assessment against candidate hardware specifications, and review the two-device pass/fail gates. Coordinate with HW-001 (#2), HOST-001 (#21), RT-001 (#20), FUS-001 (#14) and FUS-002 (#15). Do not approve a four-adapter target until two-adapter sustained operation has measured margin.
