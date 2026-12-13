# FUS-008 Android diversity runtime integration

## Hardware contract

The current RTL8812BU stream contains two raw antenna-path IQ lanes in each bank. They are two observations of the same tuned RF channel, not independent tuners. Fusion diversity may decode A and B independently to recover from path-specific fades, but it must not be presented as simultaneous reception of two different RF channels.

The existing `Radio` path combines or selects these lanes before one `FrontEnd`. That path remains the default and must remain behaviorally unchanged.

## Required runtime topology

1. On explicit fusion-diversity enable, instantiate two independent analog `FrontEnd` objects at the same sample rate and carrier shift. Each owns its own demodulator, sync detector, line PLL/flywheel, decoder state and generation identity.
2. Unpack raw path A and raw path B from the same `Bank`; do not run `Combiner::process()` before the two front ends.
3. Demodulate A and B independently on the DSP thread. Queue each discriminator block with its matching `FrontEnd` owner and source identity; preserve ordering and mark both streams discontinuous on a bank gap, stream restart, retune, rate change or mode transition.
4. Decode each block on the existing decode worker. Each completed-line callback copies its borrowed pixels immediately through `FusionLineRuntime::push_a()` or `push_b()`. The callback must not retain `CompletedLine::pixels`.
5. Run `FusionLineRuntime::process()` on one consumer thread only. Keep the existing live clock lock; never infer shared clocks or feed corrections into either decoder.
6. Assemble selected/fused rows into a frame/strip output with the same dimensions, field semantics and `LineTimes` contract as the current `FrameSink`. A frame assembler must reject mixed PAL/NTSC, field, picture-row, field-sequence or generation identities and must never publish partially stale rows.
7. If either lane is unavailable, the runtime must produce deterministic single-source output within the bounded wait/age policy. If neither source is eligible, emit no new row; do not stall or block the decoder.

## Lifecycle and compatibility

- Fusion diversity is explicitly selected; default remains the existing single `FrontEnd` plus current antenna combiner behavior.
- Retune, rate fallback, stream generation change, decoder recreation, close/open and mode changes destroy/reset both front ends, fusion queues, clock lock and frame assembly state together.
- Existing optical `LineSink` instrumentation remains independent and must not become the fusion transport.
- The A/B antenna paths share RF tuning and gain. Status/UI must call this antenna diversity, not dual-channel reception.
- Do not silently duplicate path A into B when path B is absent.
- Do not change the existing single-receiver output or its callback timing when fusion diversity is disabled.

## Validation gates

- Native tests: independent decoder generation/gap handling, frame assembly across fields, PAL/NTSC and parity boundaries, one-lane loss/recovery, queue overflow, source restart, stale rows and deterministic fallback.
- Android tests: enable/disable lifecycle, retune and reopen lifecycle, output frame dimensions/strips, UI-thread nonblocking behavior, and single-receiver regression.
- Synthetic A/B IQ replay must apply independently configurable delay, clock offset/drift, jitter, noise and fades; identical duplicated IQ alone is not sufficient.
- Hardware acceptance must measure path-specific delay/skew and sustained output latency on a real RTL8812BU adapter. Synthetic tests must not be described as hardware calibration.

## Implementation status

The native pairing, registration, quality selection, bounded fallback and live relative clock-lock primitives are in the main branch. This PR adds a reusable field-strip assembler in `native/dsp/fusion_frame_assembler.h`, and extends `FusionRuntimeResult` to carry the selected row's PAL/NTSC, field, row, generation and common-clock timestamp metadata. The assembler emits the existing line-doubled `FrameSink` strip contract and rejects partial fields, row gaps, duplicates and mid-field identity changes. Hardware-free tests cover these boundaries.

This is still a native rendering primitive, not a completed Android runtime. The following work remains before issue #76 can close:

- Split each adapter bank into raw A and B IQ paths and demodulate them through two independent `FrontEnd` instances; the existing `Combiner` path remains untouched when fusion is disabled.
- Route both decoder callbacks into separate `FusionLineRuntime` SPSC queues and run its consumer on a bounded worker path.
- Feed selected rows into `FusionFieldAssembler` and the existing `FrameGate`/screen sink, including coordinated reset on retune, stream restart, close/open and mode changes.
- Expose an explicit Android enable/disable control and status/diagnostics without blocking the UI thread.
- Add Android lifecycle/single-receiver regression tests and synthetic independent A/B IQ replay. Hardware timing/skew acceptance remains separate.
