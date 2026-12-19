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

**Status**
Draft tracking PR only. No implementation is included yet; this PR records the defect and acceptance criteria for a focused implementation.