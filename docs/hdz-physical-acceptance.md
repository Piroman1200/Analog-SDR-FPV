# HDZero physical RTL8812BU acceptance protocol

**Status: NOT RUN — target hardware evidence required.** This is the separate real-world acceptance record for the HDZero decoder, gain-control, bad-block hiding, OSD and display-path changes exposed by upstream integration PR #121. CI, synthetic IQ fixtures, saved recordings and desktop replay do not substitute for a live RTL8812BU/HDZero test.

## Test configuration

Record for every run:

- App commit SHA, APK/build identifier and build variant.
- Android device model, Android/API version, kernel/build, display model/resolution/refresh rate and thermal state.
- RTL8812BU adapter board/revision, USB VID:PID, driver/firmware, OTG cable/hub and negotiated USB link speed.
- HDZero VTX model/firmware, camera, channel, output mode/resolution/frame rate, RF power and antenna configuration.
- Antenna model, connector/cable, placement/orientation and any attenuator/coupler.
- Receiver settings: gain mode (automatic/manual/chip), manual gain value, sample rate, hide-bad-blocks level, OSD, max-screen-Hz, Vsync/front-buffer mode and all relevant picture options.
- Ambient temperature, device temperature, power source and background workload.

## Required live tests

### A. Acquisition, mode identification and stability

- Test real VTX output in each available supported mode (at minimum the modes used by the target VTX; record exact mode rather than assuming it).
- Verify channel/mode identification, decoder acquisition, sustained frame output and recovery after VTX power-cycle.
- Verify off-channel/no-VTX conditions do not produce a false stable lock or stale picture presented as live.
- Record acquisition time, lock/loss counts, frame rate, dropped frames, carrier/clock/EVM diagnostics and any mode transitions.

### B. Gain-control behaviour

- Exercise automatic gain through weak, nominal and strong RF conditions.
- Exercise manual gain and chip-owned AGC separately; record requested/actual gain and whether the app or adapter owns it.
- Increase RF level until clipping is observed, then reduce it and verify gain backs off and later recovers without repeated oscillation.
- Repeat with a nearby strong interferer and with the VTX off.
- Record gain transitions, clipping/shape metrics, EVM, lock/loss events and recovery time. Do not invent a numeric threshold before the device baseline is measured.

### C. Bad-block hiding

- Capture the same live scene with hiding enabled and disabled.
- Introduce controlled attenuation/fade so blocks are received with varying confidence, then restore the signal.
- Verify uncertain blocks retain the previous picture only for the documented bounded interval and valid new blocks replace them promptly.
- Verify the option does not freeze a whole frame, preserve stale OSD indefinitely, or hide consistently valid content.
- Record the configured thresholds, affected-block counts, visible artifacts, recovery time and decoder CPU cost.

### D. OSD and rendering path

- Verify HDZero OSD alignment, text, edges and transparency against the VTX/goggles reference.
- Exercise strip rendering and Vsync/full-frame mode; verify no tearing, stale strips, missing rows or incorrect field order.
- Where front-buffer rendering is supported, compare it with compositor rendering and record the actual presentation mode reported by the app.
- Measure internal capture-to-render/present timing separately from optical glass-to-screen latency. If optical latency is measured, use a calibrated LED/camera setup and report sample count and uncertainty.

### E. USB, lifecycle and sustained operation

- Exercise USB detach/reattach, app background/foreground, receiver stop/start, retune, VTX power-cycle and device screen off/on.
- Run a sustained live session and record exact duration, queue high-water marks/overflows, USB errors, decoder losses, CPU, memory, temperature and frame rate.
- Verify no stale frame/OSD/decoder state leaks across a new stream generation.

## Evidence template

Attach:

- Photos/wiring diagram of the physical setup.
- Device/adapter/VTX/camera/antenna/display configuration and firmware versions.
- App commit SHA, APK/build identifier and exact receiver settings.
- Raw IQ recording where permitted, app logs, diagnostics export and screen recording.
- Per-mode acquisition time, sustained frame rate, lock/loss counts, dropped frames and EVM/clock/carrier readings.
- Gain transition and clipping/recovery observations.
- Hiding on/off comparison with controlled fade levels and visible results.
- OSD/rendering observations, presentation mode and measured timing with uncertainty.
- Run duration, CPU/memory/temperature and USB errors.
- Failed/rejected runs and reasons; do not report only successful captures.

## Acceptance and reporting

- No crash, deadlock, unbounded queue growth or stale state across lifecycle/stream-generation changes.
- Live lock and decoded frames recover after the documented acquisition/restart sequence.
- Gain changes are bounded and do not oscillate continuously under a stable RF level.
- Bad-block hiding reduces visibly corrupted blocks without freezing the image or preserving stale content beyond its intended short hold.
- OSD and rendering modes show complete, correctly ordered frames.
- Report actual device/mode-specific results; do not generalize one adapter/phone to all hardware.
- Keep physical glass-to-screen latency distinct from internal software timing and synthetic replay results.
- Do not claim production readiness or close this acceptance task until real hardware evidence has been reviewed.

**Current result: NOT RUN.** No live HDZero/RTL8812BU validation is claimed by this document or its creation.
