# HW-002 — Analog video pipeline and latency baseline

- **TASK ID:** HW-002
- **STATUS:** PARTIAL — source map and reproducible measurement protocol complete; current-hardware baseline still requires a controlled run.
- **Baseline:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **Branch:** `orchestrator/hw-002`
- **Scope:** Read-only audit. No application source changes.

## 1. Pipeline map

```mermaid
flowchart TD
  A[RTL8812BU USB stream worker] -->|Bank callback: timestamp + copy| B[Radio bank queue]
  B --> C[DSP thread: unpack packed IQ]
  C --> D[Optional antenna A/B combine and repair]
  D --> E[FrontEnd::demod]
  E --> F[DC removal + NCO mix]
  F --> G[Optional halfband /2]
  G --> H[Optional channel filter]
  H --> I[FM discriminator]
  I -->|DemodBlock + source timestamp| J[Decode queue]
  J --> K[Decode thread: FrontEnd::decode]
  K --> L[Per-decoder horizontal sync / line grid]
  L --> M[Vertical sync + field rhythm / holdover]
  M --> N[PAL/NTSC line and colour decode]
  N --> O[Line/comb filter + field assembly]
  O -->|FrameSink / strips| P[FrameGate]
  P --> Q[Screen::post: copy changed rows]
  Q --> R[Render thread: take picture + texture upload]
  R --> S[OpenGL ES draw]
  S --> T[eglSwapBuffers / front buffer]
  T --> U[Compositor and physical display]
```

### USB and DSP thread boundary

1. `wsdr::Receiver` invokes the bank callback on its stream thread. The receiver contract says that callback must only copy data; DSP work there risks missing chip-side deadlines (`third_party/wifi-sdr/src/receiver.h:8-14`).
2. `Radio::on_bank()` estimates the last sample time from host `steady_clock` minus the adapter's `m.end_us`, copies the bank bytes into a vector and pushes a `Bank` into `_q` (`native/radio/radio.cpp:174-204`).
3. `Radio::dsp_loop()` pops banks from the queue, handles mode/restart state and dispatches the watch bank to `handle_watch()` (`native/radio/radio.cpp:352-438`).
4. `handle_watch()` validates tuned frequency/rate and stream sequence, unpacks the bank into complex float IQ, optionally repairs/combines antenna paths, and calls `demod_for_decoder()` with the source timestamp (`native/radio/radio.cpp:602-634`).
5. `demod_for_decoder()` obtains a pooled `DemodBlock`, calls `FrontEnd::demod()` and pushes the discriminator samples into `_decq` (`native/radio/radio.cpp:678-685`).

### FM demodulation

`FrontEnd::demod()` processes chunks of at most `kTab = 4096` input samples. It performs block-mean DC removal, NCO mixing, optional halfband decimation for 40 MS/s input, optional channel filtering, and a phase-difference FM discriminator. The code is block-wise and arranged for vectorisation (`native/dsp/demod.cpp:1-5, 49-147`).

At 40 MS/s the halfband stage produces the decoder's 20 MS/s discriminator stream. At 20 MS/s input it passes the mixed stream without that decimation. The optional channel filter is steered from decoder sync quality; it is not a general-purpose cross-receiver synchroniser.

### Decode, sync and picture assembly

- The decode thread pops `DemodBlock` entries and calls `FrontEnd::decode()`; queue drops propagate a `gap` flag so the decoder can re-phase (`native/radio/radio.cpp:688-723`; `native/radio/decode_queue.h:14-54`).
- `FrontEnd::decode()` passes the discriminator block and its source-time watermark into `Decoder::push_block()` (`native/dsp/video.h:142-159`; `native/dsp/video.cpp:107-129`).
- `Decoder::track()` follows the horizontal grid and hsyncs; `close_line()` checks vertical sync and the field rhythm; `LineHold` maintains the grid through weak sync and `FieldRhythm` coasts field timing where justified (`native/dsp/video.cpp:234-300, 640-705`; `native/dsp/vert_sync.cpp:8-35`; `native/dsp/field_rhythm.h:21-60`).
- Lines are decoded through the notch/line drawer or whole-line comb separator. Comb output is delayed by one NTSC line or two PAL lines. Rows are assembled into field/frame storage; optional strips are emitted as soon as enough rows are final (`native/dsp/video.cpp:524-605`; `native/dsp/line_separator.h:50-78`; `native/dsp/line_separator.cpp:270-295`).
- `FrameSink` receives RGBX frames or strips. The frame pointer is valid only during the callback (`native/dsp/video.h:21-42`).

### Frame gate and display

- `FrameGate` sits between decoder and screen. After a stream gap it hides the torn picture and the next picture (two completed pictures), subject to a 500 ms rate limit. This is a recovery/concealment policy, not steady-state DSP delay (`native/radio/frame_gate.h:12-35`; `native/radio/frame_gate.cpp:5-20`).
- Android JNI creates one `Screen` and one `Radio`; the radio's frame callback posts into the screen (`native/jni/fpvdroid_jni.cpp:48-54, 141-156`).
- `Screen::post()` copies the changed RGBX rows into `_pending` under a mutex and notifies the render thread. It records frame/strip timing and the time the data was posted (`native/render/screen.h:78-112`).
- The render thread takes the dirty rows into its own `_last` image. A whole frame can swap the two CPU buffers; partial updates are copied (`native/render/screen.h:249-289`).
- `VideoRenderer::upload()` creates the texture with `glTexImage2D` and updates changed rows with `glTexSubImage2D`; `draw()` issues the GL draw (`native/render/video_renderer.cpp:188-203, 236-260`).
- `Screen::present()` draws, calls `eglSwapBuffers()`, and records timing. The window uses `eglSwapInterval(0)`; front-buffer mode can draw into the buffer the display is showing (`native/render/screen.h:414-429, 448-481`).
- The display timing extension is used where available. Otherwise the expected display time is estimated from compositor timing; front-buffer mode estimates the next scan from the time drawn plus half a refresh (`native/render/display_timing.cpp:14-32, 50-61`; `native/render/screen.h:448-475`).

## 2. Queue, copy and buffering inventory

| Boundary | Current behaviour | Latency / risk |
|---|---|---|
| USB callback → bank queue | Copies packed bank bytes; bounded `_qcap = 512` | At the assumed 64-KiB bank size and 40 MS/s, capacity represents roughly 100 ms of maximum backlog; this is not normal residence time. Overload drops oldest banks |
| Bank queue → DSP | DSP thread pops one bank; unpacks each 64-bit word into complex float IQ | Copy/conversion cost and queue age are not separately reported |
| IQ → discriminator | `FrontEnd::demod()` allocates/reuses output vector; 4096-sample chunks; DC, mix, halfband, optional filter, discriminator | Filter group delay and block service time should be measured, not inferred from CPU averages |
| DSP → decode queue | Pooled float buffers; bounded 128 blocks, about 26 ms at 40 MS/s | Maximum representable backlog under the assumed block size/rate, not normal residence time; oldest block is dropped on overflow and the following block carries the gap |
| Decode | One decode thread per Radio; line/field sync and picture decode | CPU time measured by `kp_replay` and live `_dload`; no per-line stage timestamps |
| Decoder → FrameGate → Screen | Callback on decode thread; FrameGate may suppress frames after gaps | Screen callback acquires a mutex and copies changed rows; decode thread does not wait for display |
| Screen pending → render image | Whole-frame buffer swap or dirty-row copy | One additional CPU image buffer; render thread can lag and consume latest pending state |
| CPU image → GPU texture | `glTexImage2D` initially; `glTexSubImage2D` for dirty rows | Driver/transfer cost depends on platform and surface |
| GL → compositor/display | Draw + `eglSwapBuffers`; optional EGL frame timestamps | Swap duration is not the same as photon presentation; front-buffer and compositor paths differ |

Queue capacities are per Radio instance: `Radio::_qcap = 512` (`native/radio/radio.h:269-283`) and `DecodeQueue::kCap = 128` (`native/radio/decode_queue.h:23-26, 34-49`). They are upper bounds, not evidence that the queues normally fill. Instrument queue occupancy and age before changing capacities.

The decoder's `LineTimes` are generated when rows are drawn: `row_drawn()` stores the time of the newest decoder sample at that draw point, and `times_of()` takes the first/last row timestamps for the emitted strip/frame (`native/dsp/video.cpp:581-613`). The header defines this as the adapter sample that was newest as a line was drawn (`native/dsp/video.h:21-27`). In comb mode the final row uses neighbouring lines and is drawn after the separator's one/two-line lag; this timestamp is therefore a decode watermark, not a calibrated timestamp for the original row's hsync or every pixel. Use a separate source-line timestamp in the fusion work (FUS-001/FUS-002).

For fusion and latency instrumentation, preserve three distinct timestamp classes rather than collapsing them into one:
1. **Source/sample time:** the estimated time associated with the source samples / tracked line-grid origin. This is the timestamp used for cross-receiver line-time registration, with uncertainty and generation identity.
2. **Row-completion time:** when the decoder has received enough samples/neighbours to finish the exact output row. In comb mode this occurs after the one-line NTSC or two-line PAL delay; it is a processing-availability watermark, not the original row's source time.
3. **Callback-arrival time:** when the completed-row callback actually begins executing on the host thread. This includes scheduling delay after the row became available and is useful for queue/latency profiling, not source registration.

For end-to-end display measurements, keep a fourth event, **display-present time**, distinct from all three decoder timestamps. A callback timestamp must not be substituted for row-completion time, and neither may replace source/sample time.

## 3. Latency already evidenced in the repository

### Optical result recorded in README

The current README reports:

- Pixel 8 Pro, 120 Hz display;
- default settings with Vsync off;
- 240 fps recording of a flashing LED for glass-to-screen measurement;
- first visible picture change: **13 ms**;
- half the picture changed: **22 ms**.

Source: `README.md:133-141`.

This is useful historical evidence, but it is not a reproducible current baseline by itself: the repository does not include the high-speed recording, event count, exposure, shutter mode, repeated-run distribution, device thermal state or uncertainty calculation. Treat 13/22 ms as reported results, not as independently re-measured values or a guaranteed result on Raspberry Pi 5.

At 240 fps, one camera frame is 4.17 ms. The optical timing is quantised at least to that frame interval; rolling shutter, exposure and display scanout can add further uncertainty. The README does not quantify those terms.

### Built-in latency meter

The existing meter already separates several useful quantities:

- capture timestamp to compositor handoff;
- capture timestamp to display-present timestamp, where EGL provides it;
- expected display time where only compositor timing is available;
- newest decoded line to screen handoff (`to_screen`);
- render-thread interval (`render`);
- `eglSwapBuffers()` duration (`swap`).

See `native/render/latency.h:1-41, 56-75`, `native/render/latency.cpp:35-89, 99-121`, and `native/render/screen.h:448-475`.

The meter is valuable for decomposition, but its source timestamps inherit the `LineTimes` semantics above. If EGL display timestamps are unavailable, `expected` is a model of compositor/display timing, not a photon measurement. Front-buffer mode also has no normal queued-frame timestamp history; it uses the time after drawing and an estimated half-refresh scan delay.

### Existing replay and test tooling

- `kp_replay` replays `.cs16 + .json` or SigMF recordings through the same `FrontEnd`. It can inject noise, fades, dropped samples, frequency shifts and sync-level flashes; `--grid` writes line/field tracking diagnostics (`native/tools/kp_replay.cpp:1-45, 285-299, 324-405`).
- `kp_replay` separately times demod and decode CPU service time and reports milliseconds of CPU per second of IQ (`native/tools/kp_replay.cpp:326-329, 388-399, 418-435`). It does not include the live USB callback/queues, FrameGate, Screen, GPU, compositor or physical display.
- `decoder_tests.cpp` includes deterministic tests for strips, line timing, comb delay and PAL/NTSC behaviour (`native/tests/decoder_tests.cpp:77-113` and subsequent decoder tests). These validate decoding behaviour, not glass-to-screen latency.
- `kp_live --frames` can pipe decoded frames to `ffplay` (`native/tools/kp_live.cpp:1-10, 59-64, 73-86`). That is useful for visual checks, but ffplay and pipe buffering make it unsuitable as the display-latency baseline.
- `kp_render` renders a saved RGBX frame off-screen and is a visual renderer test, not a live latency benchmark (`native/tools/kp_render.cpp:1-14, 89-148`).

## 4. Latency sources to separate

Do not treat total delay as a simple sum of independent stage times: demod, decode, rendering and display are pipelined. Record both stage service times and end-to-end age.

1. **Capture / adapter:** sample acquisition, USB transfer and adapter timestamp correction.
2. **Bank delivery:** USB callback arrival, bank queue residence and bank copy.
3. **DSP service:** unpack, optional path combine/repair, DC/NCO, decimation, channel filtering and FM discrimination.
4. **Decode queue residence:** discriminator block wait before decode.
5. **Video decoding:** sync acquisition/line tracking, vertical field recognition, PAL/NTSC colour and line filtering.
6. **Algorithmic row delay:** whole-line comb separation adds one line in NTSC or two in PAL before a row is final. Whole-field output makes the top of the picture wait for the rest of the field; strips reduce that wait to roughly a strip's rows (32 field rows, about 2 ms as documented by `kStripRows`).
7. **Recovery concealment:** FrameGate can hide two completed pictures after a detected gap, subject to its rate limit.
8. **Screen handoff:** callback mutex, CPU row copy and pending-image coalescing.
9. **GPU / presentation:** texture upload, GL draw, swap, compositor scheduling and panel scanout.

The display refresh period is 8.33 ms at 120 Hz, 16.67 ms at 60 Hz. A compositor path can miss a composition deadline and wait another refresh; the existing screen code intentionally disables EGL's swap interval and aligns strips to composition where configured (`native/render/screen.h:291-300, 414-429, 448-475`). This is why the optical test and built-in meter should be run together.

## 5. Reproducible benchmark protocol

### A. Internal pipeline timing

Instrument with one host `steady_clock` domain and a per-bank/per-block sequence ID. Add timestamps only at existing handoff boundaries; do not put blocking logging in hot callbacks.

Record these events per bank:
- `t_sampled`: existing source-time estimate from adapter metadata;
- `t_bank_callback`: entry to `Radio::on_bank()`;
- `t_dsp_pop`: bank removed from `_q`;
- `t_demod_begin` / `t_demod_end`;
- `t_decode_push` / `t_decode_pop`;
- `t_row_complete`: exact decoder event when the row/strip becomes final (preserve the delayed comb middle-row identity); 
- `t_line_callback`: completed-line callback entry/arrival on the host thread (record separately from row completion);
- `t_screen_post`;
- `t_render_take`;
- `t_texture_upload_end`;
- `t_swap_begin` / `t_swap_end`;
- `t_display_present` where `EGL_ANDROID_get_frame_timestamps` is supported.

Record queue depth at push/pop and every drop. Keep `t_sampled` distinct from `t_bank_callback`: the former is a corrected estimate of source sample time; the latter includes USB delivery at the bank boundary. At the decoder boundary, separately record `t_row_complete` and `t_line_callback` (callback entry); in comb mode neither is the source-line time. Keep stage service time distinct from queue residence and display-present time.

Run at least:
1. decoder replay (isolates DSP/decode);
2. live single-adapter 40 MS/s, default settings;
3. live single-adapter 20 MS/s;
4. comb off/on;
5. whole-frame vs strips;
6. compositor vs front-buffer presentation where supported;
7. a sustained thermal run long enough to expose throttling and queue growth.

For each mode report p50, p95, p99 and max of queue residence, stage service, capture-to-screen handoff and capture-to-present. Include frame/strip cadence, dropped banks/blocks, FrameGate hidden frames, queue occupancy and CPU load. Record device, OS/kernel, adapter revision, USB port/controller, sample rate, decoder options, display refresh and thermal state.

### B. Optical glass-to-screen timing

1. Use the same analog camera, VTX, RF channel, receiver, display and camera placement for every comparison.
2. Put a bright, fast LED inside the analog camera's field of view. Drive it with a repeatable pseudorandom or coded transition sequence so transitions do not alias with the display refresh or the high-speed camera.
3. Record the physical LED and the receiver's display in the same high-speed camera shot. Place the LED and display ROI at similar sensor-row heights to reduce rolling-shutter skew.
4. Use at least 240 fps to reproduce the README test; prefer 480/960 fps or global-shutter capture for a tighter uncertainty bound. Use a short exposure (target 1 ms or less where lighting permits).
5. For each transition, identify the first displayed pixel change and the time when 50% of the defined display ROI has changed. Use image differencing against stable before/after reference images, not subjective visual estimates.
6. Collect at least 100 transitions per configuration over multiple runs. Report median, p95, p99, range and transition count. Keep first-change and 50%-changed metrics separate.
7. Run default configuration first to establish a new baseline. Then change one variable at a time: strips, comb, sample rate, front-buffer availability, queue depth, fusion disabled/enabled.
8. Keep the optical camera's frame rate/exposure and the display refresh fixed across comparisons. Record source camera and display model/refresh.
9. State the measurement uncertainty: high-speed-camera frame quantisation (4.17 ms at 240 fps, 2.08 ms at 480 fps, 1.04 ms at 960 fps), exposure duration, rolling-shutter row skew, LED transition time, and display scanout. Do not report more precision than these terms support.

This optical result is total camera-to-display latency. It includes the source camera and VTX path. Use the internal meter to separate receiver/render stages; do not subtract an unmeasured camera delay and label the remainder receiver-only.

## 6. Prioritised optimisation candidates

| Priority | Candidate | Reason | Gate before change |
|---|---|---|---|
| P0 | Add queue residence/occupancy/drop timestamps at existing boundaries | Identify whether backlog, DSP or decode is the bottleneck | Instrumentation overhead measured; no hot-path blocking |
| P0 | Preserve strips and front-buffer path where supported | Existing code and README identify these as the low-latency path | Re-run optical and EGL timing; verify no extra presents delay |
| P1 | Bound and tune bank/decode queues from measured backlog | Current caps can retain tens of milliseconds under overload | No increase in drops or sync reacquisition; compare p95/p99 |
| P1 | Avoid redundant full-frame copies in any new fusion path | Screen already owns pending and render copies; fusion should operate on completed lines | Explicit buffer lifetime/ownership; byte-identical single-source path |
| P1 | Keep per-line fusion callback bounded and non-blocking | Callback runs on decoder thread | Queue-full fallback and callback worst-case time measured |
| P2 | Optimise DSP hot loops only after profiling | `demod.cpp` is already block-wise/vectorised; decode cost depends on options | Before/after replay and live CPU/latency results |
| P2 | Review comb/colour and smooth-line settings as latency-quality trade-offs | Comb adds one/two lines; smooth lines may defer final rows | Image quality and optical latency compared under identical RF |

Do not reduce queue depth or remove copies just because their theoretical latency is large. Queue depth is also protection against scheduling stalls; a smaller queue can convert latency into dropped banks and decoder re-acquisition.

## 7. Concerns and handoff

- The README's 13 ms / 22 ms optical results are reported measurements, not independently reproduced in this audit.
- The existing internal meter has useful stage decomposition, but source-time semantics need refinement for fusion and comb-delayed rows.
- No current Pi 5 latency baseline exists in the source audit.
- No build, replay benchmark or optical test was run for this deliverable.
- Do not claim a performance improvement until the same hardware, settings, source and measurement method have before/after distributions.

**Handoff:** Reviewer should independently verify the queue/copy map, `LineTimes` semantics, display timing fallback and optical uncertainty protocol. After review, run the single-adapter baseline before changing any queue, copy or DSP code.
