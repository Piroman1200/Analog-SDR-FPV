# Pixel-region video fusion: initial architecture

**Status:** design proposal; not implemented or hardware-validated  
**Scope:** decoded analogue PAL/NTSC video from independent RTL8812BU receivers  
**Primary target:** low-latency streaming on Raspberry Pi 5; preserve the existing one-receiver path

## 1. Design decision

Fusion operates on short horizontal pixel regions, not on whole frames or whole scanlines.

The initial experiment should select a source independently for each **4-pixel region**. The region width must be configurable (initial test values: 2, 4, 8 and 16 pixels). Four pixels is a starting point, not a proven optimum.

For each region, copy the pixels from the best-aligned receiver. Do not average or alpha-blend samples from independent receivers in the first implementation. Independent receiver clocks, RF paths, demodulator noise and chroma phase can make a blend produce ghosting, softened edges or colour artifacts.

The fusion stage is downstream of each receiver's own RF acquisition, FM demodulation, sync recovery and PAL/NTSC decoding. It is distinct from coherent IQ/antenna combining.

## 2. Processing pipeline

1. **Independent receiver pipelines** — each dongle produces its own decoded video and receiver-health telemetry.
2. **Per-channel flywheel synchronisation** — run an independent horizontal flywheel synchroniser for every receiver/channel. Each instance maintains its own timing estimate and sync confidence, rides through missing or noisy sync pulses, and reacquires lock independently. Maintain the corresponding vertical/field state per channel as well; never share flywheel phase, loop-filter state or lock state between receivers.
3. **Line/field identification** — identify PAL/NTSC mode, field parity, line number and horizontal sync position for every source using that channel's own recovered timing.
4. **Inter-channel timing alignment** — after independent flywheel recovery, associate corresponding lines and estimate residual horizontal offset and clock drift between sources. Flywheel sync is not a substitute for cross-channel registration.
5. **Readiness gate** — only admit sources whose line identity and horizontal alignment are within configured limits. A source that loses sync or exceeds the alignment tolerance is temporarily ineligible.
6. **Local quality estimation** — calculate quality/confidence for each source around each output region.
7. **Region selection** — choose the eligible source with the highest score for each region, with a small hysteresis margin to avoid rapid source flapping.
8. **Streaming output** — emit the selected pixels as soon as the region decision is available. Keep buffering bounded to the minimum needed for alignment and scoring.

Single-receiver mode must bypass fusion and retain existing behaviour and latency.

## 3. Region size and local context

The selector's output granularity is the region width, initially 4 pixels. Quality estimation may use a wider context window (for example 16–32 pixels around the region) to avoid making a noisy decision from only four samples. The context window must not force a full-line or full-frame wait.

Keep region width and quality-window width as separate parameters:

- `selection_region_px`: initial value 4; test 2, 4, 8 and 16.
- `quality_context_px`: initial experiment 16–32, clipped at line boundaries.
- `max_horizontal_offset_px`: configurable; determine safe value from replay tests.
- `switch_hysteresis`: minimum score advantage required to change source.

Do not lock these values as final defaults until synthetic and recorded-stream tests quantify visual quality and delay.

## 4. Quality model

Start with explainable, independently logged features. Candidate features, subject to availability in the decoder:

- **Sync confidence:** per-channel flywheel lock state, line/field lock state, horizontal timing stability, phase-error history and recent sync-loss events.
- **Luma noise:** robust local high-frequency/noise estimate; distinguish noise from genuine edges where possible.
- **Clipping/overload:** fraction of samples near decoder limits and evidence of RF/ADC overload.
- **Chroma confidence:** colour-burst lock/phase confidence and PAL/NTSC colour-decoder validity. A chroma failure should not automatically discard usable luma if the output format can represent that distinction.
- **Local decode validity:** missing/invalid samples, line concealment or decoder recovery flags.
- **Temporal stability:** a weak tie-breaker only; moving objects and scene changes must not be mistaken for receiver degradation.

Use hard eligibility gates for invalid sync/alignment, then a weighted score for eligible sources. Normalize feature ranges before weighting. Keep per-feature telemetry so weights can be tuned from replay data rather than guessed.

Do not use RSSI alone as the region-quality score: received power is not equivalent to decoded picture quality.

## 5. Timing and colour correctness

- Align corresponding active-video samples, not merely line-start callbacks.
- Preserve PAL/NTSC line cadence, field parity, active-video start and pixel/sample clock metadata from each channel's independent flywheel synchroniser.
- Give every channel its own flywheel loop/filter state, oscillator or numerically controlled phase accumulator, holdover state, acquisition state and lock-quality telemetry. Do not couple these states across receivers.
- The flywheel should coast through absent or corrupted sync pulses using its recent period/phase estimate, with bounded holdover and explicit confidence decay; reacquisition must be controlled to avoid abrupt line timing jumps.
- Keep per-channel flywheel recovery separate from the later cross-channel alignment estimator: each decoder first recovers a stable local raster, then fusion registers those rasters to a common output coordinate system.
- Account for horizontal offset and clock-rate drift. Re-estimate alignment over time and reject a source when uncertainty exceeds the safe limit.
- Do not splice a region across sources if their sample positions are not registered closely enough.
- Treat chroma carefully: PAL phase alternation and NTSC colour-subcarrier phase mean that matching luma coordinates alone may not guarantee compatible chroma. The first implementation copies a complete decoded pixel (all components) from one source for each region.
- Define behaviour at line edges and when no secondary source is eligible. Fall back to the best valid source; if none is valid, preserve the existing no-signal/decoder concealment behaviour.

## 6. Latency and memory constraints

The design is line-streaming, not frame-buffered. Avoid waiting for a complete line if a region can be scored and emitted earlier.

The minimum practical buffering depends on decoder output timing and the alignment estimator. Measure it; do not claim zero added latency. Instrument:

- decoder-to-fusion queue depth per source;
- alignment offset and drift;
- region decision time;
- fusion-added latency (median and high percentile);
- source changes per line and per frame;
- invalid-region and fallback counts;
- CPU time and memory bandwidth.

The fusion stage must not add an unbounded queue or block the single-receiver acquisition path.

## 7. Development sequence

### Stage A — interface and replay fixtures

Inspect the existing decoder/render interfaces and document the actual pixel format, line callback timing, PAL/NTSC metadata, field representation and buffer ownership. Define a narrow input contract for a decoded line plus timing/quality metadata. Add deterministic synthetic fixtures with two sources, known horizontal offsets, noise and dropouts.

### Stage B — verify and expose existing per-decoder synchronisation

The current decoder already contains per-instance horizontal line PLL/flywheel and vertical/field tracking state (including line closure, vertical sync and field rhythm). Do not implement a second flywheel algorithm by default. First verify the existing state is fully owned by each independent decoder instance, document lock/holdover/reacquisition behaviour from source and tests, and expose only the metadata needed downstream. Change the synchroniser algorithm only if a measured or source-demonstrated deficiency requires it. Test that loss or corruption of sync in one decoder instance cannot perturb another, including missing pulses, noisy pulses, line-period variation and clock-rate mismatch.

### Stage C — cross-channel alignment only

Implement and test line/field association and residual horizontal offset/drift estimation after each channel has recovered its own raster, without changing displayed pixels. Report when a source is eligible.

### Stage D — selector prototype

Implement configurable hard selection at 2/4/8/16-pixel granularity. Initially use synthetic inputs and offline replay. Keep the one-source path as a strict bypass. Compare against best-whole-line selection.

### Stage E — quality model

Add local quality features incrementally, log scores and decisions, and tune against repeatable clean/noisy/fading recordings. Add hysteresis only after measuring switching behaviour.

### Stage F — live two-receiver validation

Only after replay tests pass, test two physically independent receivers. Record hardware revisions, USB topology, driver/kernel, sample rate, RF conditions, timing drift, CPU, USB throughput, dropped blocks, and glass-to-screen latency. Four receivers are out of scope until two-receiver results justify scaling.

## 8. Required tests

- One receiver: output is byte-identical to the bypass path.
- Two equal-quality receivers: deterministic tie-break and no unstable switching.
- One receiver degraded in only selected regions: selector changes source at region boundaries.
- Known horizontal offsets: correct registration or explicit ineligibility.
- Clock drift: alignment estimate tracks drift and rejects unsafe regions.
- Sync loss / dropped line / field-parity mismatch: only the affected channel's flywheel loses confidence; other channels remain undisturbed.
- Flywheel holdover: missing/noisy sync pulses cause bounded coast-through, confidence decay and stable reacquisition without uncontrolled phase jumps.
- Independent-loop isolation: perturbing one channel's sync timing must not change another channel's flywheel state.
- Cross-channel registration: independently recovered rasters are aligned before region selection.
- PAL and NTSC: correct line and field association; no chroma phase discontinuities at source boundaries.
- Region sizes 2, 4, 8 and 16: compare artifacts, switching rate and added latency.
- No valid source: existing no-signal/concealment behaviour remains intact.

## 9. Explicit non-goals for the first prototype

- Coherent multi-dongle IQ combining or RF phase locking.
- Pixel averaging, alpha blending or super-resolution.
- Full-frame buffering.
- Four-receiver optimization before two-receiver evidence.
- Changing or replacing the existing single-receiver decoder/render path.

## 10. Open questions to resolve from source inspection

1. Does the current decoder already implement a flywheel sync loop, and can it be instantiated independently for every receiver/channel?
2. What exact decoded pixel format and colour representation does the current analog decoder expose?
3. Can the decoder expose stable line number, field parity, active-video start and per-line confidence without extra buffering?
4. Is the current renderer fed complete lines, strips, or another chunk size?
5. Which decoder signals can quantify chroma-burst validity and local noise?
6. What horizontal registration tolerance is achievable with the current independent RTL8812BU clocks?

These are implementation gates. Do not invent interfaces or duplicate the decoder before answering them from the current source.
