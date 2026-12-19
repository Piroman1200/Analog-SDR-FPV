## Bug report / implementation scope

**Observed behaviour**
- The top rows of the video image visibly move/wobble vertically.
- This occurs in all diversity modes: Off, Best, Combine and Fusion.
- Since it reproduces without Fusion, the defect is in a shared video timing/synchronization/rendering path or a common upstream dependency, not solely Fusion.
- Vsync changes the symptom but has been reported to result in no visible video in one configuration.

**Expected behaviour**
- Stable, evenly spaced raster rows and stable vertical position in every mode.
- Vsync on presents complete coherent frames; Vsync off may reduce latency but must not introduce vertical displacement or undocumented row tearing.
- Mode changes do not alter common raster geometry or vertical origin.

**Investigation starting points**
- Common analog decoder line/field timing and PAL/NTSC field assembly.
- `native/render/video_renderer.cpp` and `native/render/screen.h` presentation path.
- Front-buffer / band rendering and Vsync handling.
- Compare all four modes using the same captured input.

**Acceptance criteria**
1. Reproduce the wobble from a deterministic capture/replay fixture.
2. Identify the first stage where row/field timing or vertical origin changes.
3. Fix shared timing/assembly/rendering rather than adding a Fusion-only workaround.
4. Add regression coverage for row ordering, field boundaries and Vsync/band presentation.
5. Verify all four modes with identical input; report hardware testing separately.

**Root cause identified**

`Screen::take_picture()` swaps the complete `_pending` and `_last` buffers when the accumulated dirty range covers the full raster. This intentionally leaves `_pending` one full frame behind. On the next callback, `Screen::post()` restores `_pending` by copying the decoder's complete backing raster, even when that callback is only a strip. However, the old code marked only `f.y0..f.y1` dirty. The GPU therefore uploaded only that strip while the rest of the texture remained from the previous frame. This creates stale raster bands and can present as moving/wobbling rows; the path is shared by all diversity modes.

**Implementation**

- The post path now records the entire raster as dirty whenever it restores a buffer after the swap.
- Ordinary strip callbacks still accumulate only their changed row range.
- The copy-and-damage decision is factored into `update_frame_buffer()` in `native/render/frame_damage.h`; both Android `Screen::post()` and host tests call this exact operation.
- Host regression tests verify that a strip callback after a buffer swap restores every row from the decoder's full backing raster and marks the full raster dirty, while ordinary strips copy and mark only their own rows.
- These tests cover the copy/damage seam, not EGL upload, row/field assembly, Vsync scheduling or on-device presentation.

**Validation**

- Host screen regression coverage is included in the existing `kp_screen_tests` target.
- Exact-head native CI and Android build for the integration seam are pending.
- Physical comparison in Off, Best, Combine and Fusion remains required.

**Status:** implementation committed; awaiting exact-head CI and device verification.