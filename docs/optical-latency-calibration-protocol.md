# Optical latency hardware calibration protocol

## Purpose and limits

This protocol validates the app's optical-loopback result against a physical reference. It does **not** make a high-speed-camera comparison, by itself, an isolated measurement of USB transport delay. The observed end-to-end difference also contains camera exposure/readout, decoder timing, display scanout and panel response.

Do not apply a fixed correction to the reported latency from one comparison. Record repeatability and uncertainty first.

## Setup

- The Android device runs the optical-loopback test and displays both the PRBS target and the live received-video inset.
- The analog camera views the target area on that same display and transmits the image through the receiver under test.
- A high-speed camera records the Android display so the target transition and the corresponding first visible change in the live inset appear in the same recording.
- Use at least 1,000 fps where possible, a short fixed exposure, fixed focus/exposure, and a camera angle that minimizes display reflections and geometric distortion.
- Keep the receiver, antenna, RF channel, camera, Android device, display refresh rate and app settings fixed for each comparison series.
- Record the Android device model, OS build, refresh rate, receiver/camera configuration, app commit, selected presentation timestamp provider and test mode.

## Capture procedure

1. Allow the device and receiver to reach steady operating temperature. Fix the Android display refresh rate; disable adaptive refresh if the device exposes that setting.
2. Frame the target and the live inset together. Ensure both the target transition and the inset are large enough to identify individual raster changes.
3. Start a fresh optical measurement. Record the full run and save the automatically generated plain-text result summary. The app does not generate a telemetry ZIP.
4. Repeat at least five accepted runs without changing the setup. Repeat a second series after deliberately changing one controlled variable only if investigating that variable.
5. For each transition, identify the first high-speed-camera frame in which the physical target changes, the first frame in which the corresponding live inset changes, and the app's first-changed-row result for the same transition where identity can be established unambiguously.
6. Reject captures with dropped high-speed-camera frames, obscured target/inset, automatic exposure changes, ambiguous transition matching or an optical test run rejected by the app.

## Analysis and uncertainty

- Convert frame separation to milliseconds using the camera's verified frame interval, not its nominal menu setting alone.
- Report the median, MAD, p95 and number of matched transitions for each run and across runs.
- Include at least one camera-frame interval as quantization uncertainty, plus measured frame-rate uncertainty and any known rolling-shutter/exposure uncertainty.
- Compare first-visible-change with the app's first changed row, not its full-frame endpoint. Full-frame completion intentionally includes interlaced-field completion.
- Keep target request-to-vsync and vsync-to-present separate. A SurfaceFlinger fence is a compositor timestamp, not a panel-photon timestamp; an HWUI callback is only a frame-commit proxy.
- Do not subtract the camera comparison residual from the app result unless the reference boundary, systematic delays and uncertainty are independently characterized.

## What this setup can and cannot calibrate

The app's optical correlation ends at the receiver-output `FrameSink` callback timestamp, taken after Fusion assembly, `FrameGate` and `g_screen->post()`. The high-speed-camera comparison ends at the first visible change in the received inset on the Android panel. Those are different endpoints: the camera interval additionally includes renderer/compositor scheduling, received-frame presentation and panel scanout/response after the receiver callback. Do not attribute that residual to USB transport or decoder processing alone. The separate received-preview EGL/compositor timing diagnostic is not a one-to-one optical transition measurement.

The camera recording can validate the end-to-end optical loopback boundary visible on the Android panel and quantify its repeatability. It cannot uniquely identify USB delivery offset because the adapter's BankMeta::end_us is a relative chip interval, not an absolute adapter clock, and the callback timestamp is taken after host delivery.

An isolated adapter/USB acquisition-offset estimate requires an independently timestamped event at the adapter input or a trustworthy adapter-clock-to-host-clock mapping. Capture that event and the host callback against a shared reference clock, fit offset and rate separately, and report residual distribution and confidence bounds. Without that instrumentation, leave the absolute source-time offset uncalibrated.

## Required evidence before claiming calibration

- Exact app commit and saved plain-text result summary for every run; retain any separately captured raw diagnostic evidence with its own provenance.
- Original high-speed-camera recordings and frame-rate verification.
- Matched transition table with frame indices and app values.
- Median, MAD, p95, sample count and uncertainty budget.
- Explicit separation of measured end-to-end residual from any inferred adapter-only offset.
- No unexplained constant correction or claim that synthetic tests establish physical accuracy.