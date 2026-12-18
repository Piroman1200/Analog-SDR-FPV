# Analog FPV audio reception — design and implementation plan

## Status

Research/design proposal only. This PR does not claim that audio reception is implemented or hardware-validated. The next implementation pass must inspect the current RF/FM-demodulator and Android audio-output paths and prove that the required sound-subcarrier bandwidth survives the existing DSP decimation/filter chain.

## Problem

Some analog FPV VTXs transmit microphone audio alongside the analog video; others are video-only. The receiver currently focuses on recovering PAL/NTSC composite video. Audio reception should be optional and must not add another SDR capture, interfere with video/Fusion, or impose ongoing work when muted/disabled.

## How analog FPV audio is carried

A typical analog 5.8 GHz FPV link uses wideband FM on one RF carrier. The composite-video waveform is the main modulation input. On VTXs with audio support, audio is commonly FM-modulated onto a sound subcarrier and multiplexed with the video baseband before the combined waveform FM-modulates the 5.8 GHz carrier.

At the receiver:
1. Tune and capture the same RF channel used for video.
2. Perform the existing wideband RF FM demodulation.
3. Split the recovered composite/baseband signal into independent video and audio branches before any video-only low-pass filter or decimation that would discard the audio subcarrier.
4. In the audio branch, isolate the candidate sound-subcarrier band, demodulate its FM, de-emphasize/filter as appropriate to the transmitter format, resample to the Android playback rate and output mono PCM.
5. Keep the existing video branch and its timing/decoder behavior unchanged.

This is not the same as decoding a separate 2.4 GHz RC/control link, and it does not mean every VTX carries audio.

### Frequency-format caveat

Do not hard-code a broadcast-TV sound frequency as a universal FPV value. Conventional broadcast standards use different sound-carrier offsets (for example 4.5 MHz for NTSC-M, 5.5 MHz for PAL-B/G, 6.0 MHz for PAL-I and 6.5 MHz for PAL-D/K). Those are broadcast-system references, not proof that every FPV VTX uses one of those offsets. FPV equipment may use a sound subcarrier within its wideband-FM baseband, and implementations vary. Confirm the actual subcarrier frequency, deviation, bandwidth and pre-emphasis from real supported VTXs or measured IQ/baseband captures before selecting defaults.

References:
- PySDR, “Analog FPV Video Signals”: https://pysdr.org/content/fpv_video.html — explains the wideband-FM FPV signal and notes that audio may be added to the video signal; its example capture is explicitly a no-audio example.
- RSGB, “Using cheap 5.8GHz drone equipment for 6cm ATV”: https://rsgb.org/main/files/2020/01/201802_get-on-6cm-ATV.pdf — describes audio subcarriers (including 6.0/6.5 MHz in the equipment discussed) in wideband-FM video links.
- onsemi AND8261/D: https://www.onsemi.com/pub/collateral/and8261-d.pdf — summarizes analog broadcast video/sound formats and demonstrates why sound-carrier offsets depend on the video standard. Use this as background only, not as an FPV VTX specification.

## Proposed architecture

```
USB SDR IQ (existing capture; one stream)
        |
 existing channel filter / wideband FM discriminator
        |
        +---- existing video branch (unchanged) ----> PAL/NTSC decoder -> display
        |
        +---- optional audio branch
                 |
          candidate subcarrier BPF
                 |
          subcarrier FM discriminator
                 |
          de-emphasis + audio LPF
                 |
          resampler / bounded PCM queue
                 |
          Android low-latency AudioTrack (mono)
```

The audio tap must be placed at the earliest point where the wideband FM discriminator output still contains the sound subcarrier. If current video DSP filtering/decimation removes it, the design must branch before that stage. Do not duplicate the USB stream or run a second RF capture.

## Receiver-selection behavior

Audio routing must follow the application's selected receiver mode; the mode named **Off** is not the audio mute control. Provide a separate audio enable/mute control.

- **Off:** use receiver A as the single-source baseline (no A/B combining).
- **Best:** use the receiver selected by the existing Best-mode quality/selection policy, including its hysteresis and transition behavior.
- **Combine:** combine audio from A and B rather than silently degrading to A-only or Best. The implementation must account for receiver timing offsets and level differences: align streams, normalize/weight them using measured signal quality, prevent clipping, and bound any alignment buffer. If reliable alignment cannot be established, expose a deterministic safe fallback and diagnostic rather than producing unstable/echoing audio.
- **Fusion:** select the audio from whichever receiver, A or B, has the **higher contribution percentage** in the current video-fusion output. Use the existing A/B contribution percentages (not an independent RSSI guess); update the source as those percentages change, with hysteresis/click-safe transitions. If percentages are unavailable or tied, retain the previous valid source or fall back deterministically to Best mode.

The audio source-selection/mixing path must never block or reset video/Fusion processing. Audio mute/disable stops audio processing independently of the selected video mode.

## Initial feature scope

- Optional mono audio reception and playback.
- Android AudioTrack output, initially 48 kHz PCM (resampling from the DSP-native rate).
- Mute and volume control.
- Audio enable/disable control; disabled means no audio DSP or playback work.
- Audio routing follows Off/Best/Combine/Fusion semantics defined above; Fusion follows the higher A/B video-contribution percentage.
- Bounded queues and explicit overflow/underrun counters; no unbounded buffering or recording.
- Graceful silence when the VTX has no audio or the subcarrier is not detectable.
- No changes to the existing video output, latency-test behavior or diagnostics capture format in the first implementation.

## Implementation checklist

- [ ] Inspect and document the current IQ → channel filter → RF FM discriminator → video filter/decimator data path.
- [ ] Verify whether the sound-subcarrier band is preserved at the proposed audio tap; add a deterministic captured/synthetic fixture with known audio modulation.
- [ ] Establish supported subcarrier frequency/deviation/bandwidth from at least one real VTX or a verified reference capture. Keep frequency configurable internally until evidence supports a default.
- [ ] Implement a bounded, optional audio DSP branch without extra USB reads or unbounded allocations.
- [ ] Add subcarrier detection/quality gating so video-only VTXs produce silence rather than noise.
- [ ] Add Android mono PCM playback with lifecycle-safe start/stop, mute, volume, underrun recovery and device-route changes.
- [ ] Implement Off (A-only), Best (existing best-source policy), Combine (aligned/weighted A+B audio mix), and Fusion (audio from the A/B receiver with the higher video-fusion contribution percentage).
- [ ] Add deterministic fallback when Fusion contribution percentages are unavailable/tied; make source changes click-safe.
- [ ] Verify Combine alignment, gain normalization, clipping protection and bounded buffering under receiver clock/timing offsets.
- [ ] Add native tests for tone recovery, frequency offset, noise/no-audio rejection, clipping, queue overflow and enable/disable lifecycle.
- [ ] Add Android tests for playback lifecycle and audio focus/routing where feasible.
- [ ] Measure incremental CPU, memory, queue depth and audio latency on representative devices; verify disabled-mode overhead is negligible.
- [ ] Run the relevant native and Android build/test matrix on the exact PR head.
- [ ] Hardware acceptance: verify at least one audio-capable VTX and one video-only VTX; test PAL and NTSC if supported by the hardware.

## Acceptance criteria

1. Audio-capable supported VTX produces intelligible mono audio synchronized closely enough to the displayed video for FPV use.
2. Video-only VTX produces silence (not sustained noise) and does not destabilize video lock.
3. Audio disabled incurs no ongoing audio DSP/playback work and no additional SDR capture.
4. Audio queues are bounded; overload and underrun recover without blocking the video/DSP worker.
5. Off uses A only; Best follows the existing Best policy; Combine combines aligned A+B audio with bounded buffering and controlled gain; Fusion selects the receiver with the higher current A/B video-fusion contribution percentage.
6. Existing video modes, Fusion, latency tests and diagnostics remain regression-free.
7. CPU, memory and latency impact are measured; no performance claim is accepted without device evidence.

## Risks and open technical questions

- Some existing DSP stages may low-pass/decimate the discriminator output below the sound-subcarrier frequency. The exact tap point and rate are implementation blockers until inspected.
- VTX audio implementations and subcarrier parameters may differ. A single fixed frequency could fail across hardware.
- Weak RF conditions may make the sound subcarrier noisy before video becomes unusable; detection and squelch need careful tuning to avoid pumping/clicks.
- Audio switching between receivers can click or momentarily interrupt playback; use short crossfade/ramp or controlled mute around source changes.
- Combine can produce echo, comb filtering or clipping if A/B audio timing and levels are not aligned; mixing must be validated with recorded dual-receiver fixtures before enabling it by default.
- Fusion contribution percentages may be unavailable during startup, loss of lock or telemetry gaps; define and test the deterministic fallback.
- The sound-subcarrier path may increase CPU load. Prefer efficient filtering/decimation and avoid per-sample allocations.

## Scope exclusions

- No audio transmission.
- No audio recording or diagnostic-log expansion.
- No stereo requirement in the first version.
- No extra receiver/dongle or separate RF channel.
- No guarantee of compatibility with VTXs that do not transmit audio.
