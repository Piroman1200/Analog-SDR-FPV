# TASK FUS-003 — Pixel-region selection, quality metrics and colour correctness

STATUS: READY

## Objective
Design the post-decoder selector that chooses the best receiver independently for small horizontal pixel regions, initially on the order of a few pixels.

## Scope
- Compare candidate region widths of 2, 4, 8 and 16 pixels; recommend an initial experimental default and explain trade-offs.
- Define a local quality score that can be computed incrementally with low CPU cost. Consider sync/registration confidence, clipping, noise, burst/chroma validity, luma stability, dropout and edge discontinuities.
- Specify hard source selection: copy a complete decoded pixel/sample from one receiver for each region. Do not average or blend unrelated composite/chroma streams.
- Analyze PAL chroma phase alternation and NTSC colour-subcarrier phase. Explain how decoder output format and pixel boundaries affect safe switching.
- Define hysteresis, minimum dwell, invalid-region handling and how to prevent rapid source toggling or visible seams.
- Consider a wider quality-analysis window than the actual selected output region without increasing end-to-end buffering.
- Preserve exact single-receiver output when fusion is disabled or only one channel is valid.

## Explicit requirements
- The output decision granularity is spatial regions of a few pixels, not whole frames or whole scanlines.
- Selection must operate on already-decoded, registered pixels; no composite-video waveform mixing.
- No blending between independently decoded receiver pixel values unless a mathematically justified colour-space operation is separately demonstrated.
- Prioritize latency and low compute over sophisticated image processing.

## Constraints
- Design/research only; do not modify application source.
- Inspect actual decoded pixel format and colour pipeline before making assumptions.
- Separate verified source facts, design proposals and unverified hypotheses.

## Deliverable
`agents/claude-3/results/001-pixel-region-fusion-selector.md`

## Acceptance criteria
A region-selector algorithm/pseudocode, quality-score definition, chroma/colour safety analysis, parameter table for 2/4/8/16 pixels, latency/CPU considerations and objective image-quality tests.
