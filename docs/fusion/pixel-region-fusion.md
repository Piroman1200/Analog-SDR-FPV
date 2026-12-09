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
2. **Line/field identification** — identify PAL/NTSC mode, field parity, line number and horizontal sync position for every source.
3. **Timing alignment** — associate corresponding lines and estimate horizontal phase/offset. Track drift continuously; do not assume independent dongles share a sample clock.
4. **Readiness gate** — only admit sources whose line identity and horizontal alignment are within configured limits. A source that loses sync or exceeds the alignment tolerance is temporarily ineligible.
5. **Local quality estimation** — calculate quality/confidence for each source around each output region.
6. **Region selection** — choose the eligible source with the highest score for each region, with a small hysteresis margin to avoid rapid source flapping.
7. **Streaming output** — emit the selected pixels as soon as the region decision is available. Keep buffering bounded to the minimum needed for alignment and scoring.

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

- **Sync confidence:** line/field lock state, horizontal sync timing stability and recent sync-loss events.
- **Luma noise:** robust local high-frequency/noise estimate; distinguish noise from genuine edges where possible.
- **Clipping/overload:** fraction of samples near decoder limits and evidence of RF/ADC overload.
- **Chroma confidence:** colour-burst lock/phase confidence and PAL/NTSC colour-decoder validity. A chroma failure should not automatically discard usable luma if the output format can represent that distinction.
- **Local decode validity:** missing/invalid samples, line concealment or decoder recovery flags.
- **Temporal stability:** a weak tie-breaker only; moving objects and scene changes must not be mistaken for receiver degradation.

Use hard eligibility gates for invalid sync/alignment, then a weighted score for eligible sources. Normalize feature ranges before weighting. Keep per-feature telemetry so weights can be tuned from replay data rather than guessed.

Do not use RSSI alone as the region-quality score: received power is not equivalent to decoded picture quality.

## 5. Timing and colour correctness

- Align corresponding active-video samples, not merely line-start callbacks.
- Preserve PAL/NTSC line cadence, field parity, active-video start and pixel/sample clock metadata.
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

### Stage B — alignment only

Implement and test line/field association and horizontal offset/drift estimation without changing displayed pixels. Report when a source is eligible. Test clock-rate mismatch and intermittent sync loss.

### Stage C — selector prototype

Implement configurable hard selection at 2/4/8/16-pixel granularity. Initially use synthetic inputs and offline replay. Keep the one-source path as a strict bypass. Compare against best-whole-line selection.

### Stage D — quality model

Add local quality features incrementally, log scores and decisions, and tune against repeatable clean/noisy/fading recordings. Add hysteresis only after measuring switching behaviour.

### Stage E — live two-receiver validation

Only after replay tests pass, test two physically independent receivers. Record hardware revisions, USB topology, driver/kernel, sample rate, RF conditions, timing drift, CPU, USB throughput, dropped blocks, and glass-to-screen latency. Four receivers are out of scope until two-receiver results justify scaling.

## 8. Required tests

- One receiver: output is byte-identical to the bypass path.
- Two equal-quality receivers: deterministic tie-break and no unstable switching.
- One receiver degraded in only selected regions: selector changes source at region boundaries.
- Known horizontal offsets: correct registration or explicit ineligibility.
- Clock drift: alignment estimate tracks drift and rejects unsafe regions.
- Sync loss / dropped line / field-parity mismatch: invalid source is excluded.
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

1. What exact decoded pixel format and colour representation does the current analog decoder expose?
2. Can the decoder expose stable line number, field parity, active-video start and per-line confidence without extra buffering?
3. Is the current renderer fed complete lines, strips, or another chunk size?
4. Which decoder signals can quantify chroma-burst validity and local noise?
5. What horizontal registration tolerance is achievable with the current independent RTL8812BU clocks?

These are implementation gates. Do not invent interfaces or duplicate the decoder before answering them from the current source.
