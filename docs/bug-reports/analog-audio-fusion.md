## Analog audio reception / Fusion switching

**Original symptoms**
- Delayed analog audio startup after video reception begins.
- Static/noisy audio or unstable A/B switching in Fusion.
- Excessive user-facing RF tuning controls.

**Implemented behaviour**
- Audio is an optional branch of the existing receiver path; it does not add another SDR capture.
- Off uses the legacy A stream, Best follows the existing selected IQ path, and Combine uses the existing coherent pre-demodulator IQ combiner before audio demodulation.
- Fusion continuously demodulates A and B with independent DSP state and selects PCM using the same rolling A/B pixel-contribution totals as video Fusion.
- Fusion switching uses a 5% contribution lead, 350 ms confirmation and 500 ms minimum dwell. SingleA/SingleB fallback switches immediately.
- Both Fusion demodulators remain warm while one is unselected; the output transition is ramped without resetting either DSP state.
- The Fusion selection gate is applied only to Fusion-tagged blocks. Legacy Off/Best/Combine audio is not suppressed by a stale previous Fusion-B selection. Decoder topology, rather than the requested diversity setting, identifies the active path when Fusion is reduced to a legacy path on constrained devices.
- The normal UI exposes audio enable/mute and volume. Subcarrier, deviation and de-emphasis remain internal provisional defaults.

**Regression coverage**
- Deterministic selector tests cover near-ties, candidate reversal, confirmation interval, minimum dwell and immediate single-source fallback.
- A dual-demodulator continuity test verifies B remains synchronized while A is selected and matches a continuously running reference after switching.
- Publication tests verify Fusion-only lane filtering, legacy A publication after a prior B selection, selected-B publication and stale source-generation rejection.

**Validation**
- Exact PR head: `5df4934e82703face85b5e245fa52c17a1998b90`.
- Native CMake / CTest: passed.
- Full native CTest with ASan + UBSan: passed.
- Synthetic PAL / NTSC IQ replay: passed.
- Android unit tests and debug APK: passed.
- APK packaging: passed.
- Android runtime substitution of modified LGPL libusb: passed.
- Compiler-resolved Kestrel license include closure: passed.
- Reproducible source bundle with pinned submodules: passed.

**Still pending — hardware acceptance**
1. Verify actual sound-subcarrier frequency, deviation, bandwidth and pre-emphasis/de-emphasis with a real audio-capable VTX or verified capture; 6.5 MHz / 75 kHz / 75 μs remain provisional.
2. Measure audio startup latency, CPU load, queue behaviour and video-quality impact of the wider channel filter on the target receiver.
3. Verify Off, Best, Combine and Fusion audio quality with real receiver timing/phase/level differences, including source loss and recovery.
4. Test with one audio-capable VTX and one video-only VTX.

**Status:** software implementation complete; exact-head automated validation green; ready for independent review. Hardware/VTX acceptance is pending and is not claimed.
