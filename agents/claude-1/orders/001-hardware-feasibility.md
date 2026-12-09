# TASK HW-001 — RTL8812BU hardware and USB acquisition audit

STATUS: READY

## Objective
Establish what candidate USB Wi-Fi adapters can actually do in the fpvDROID analog receiver architecture.

## Scope
- Audit COMFAST CF-924AC V2 and BL-M8812EU candidates; identify exact board revision, chipset, USB VID:PID and RF front end.
- Inspect current `third_party/wifi-sdr`, submodule revision, driver and `native/dsp/wifi.*` / radio acquisition path.
- Verify supported Linux/Android/Windows paths from primary sources and actual code.
- Explain the RF-to-IQ-to-video signal chain; do not assume any generic Wi-Fi dongle can directly demodulate analog FPV.
- Compare alternatives only where evidence supports them. Prior ideas include ADV7180/TVP5150 composite-video decoding and RCA-to-HDMI/DVR pass-through; treat prior observations as unverified bench notes.

## Constraints
- Separate VERIFIED FACTS, ASSUMPTIONS and UNKNOWNs.
- Use datasheets, kernel sources, USB IDs, board teardowns and reproducible tests.
- No application code changes and no purchasing recommendation without exact revision evidence.

## Deliverable
`agents/claude-1/results/001-hardware-feasibility.md` with signal-chain diagram and GO / NO-GO / CONDITIONAL conclusion.
