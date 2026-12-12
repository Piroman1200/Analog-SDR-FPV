# TASK ORCH-001 — Integration plan for SDR-FPV

STATUS: PARTIAL

## FINDINGS

### VERIFIED FACTS

Baseline inspected at `main`, commit `ac67c50977622743abee74ae7742a9608c75d617` (2026-12-09). The earlier report revision used `c2c5d0d...`; this reconciliation updates the baseline after the licensing fix was merged.

#### Dependency and module map

| Layer | Paths / targets | Responsibility | Portability boundary |
|---|---|---|---|
| Android application | `android/app/src/main/java/com/fpvdroid/app/`, `android/app/build.gradle.kts` | Kotlin UI, USB permission/device lifecycle, app settings and presentation | Android framework; keep outside portable core |
| Android native bridge | `native/jni/fpvdroid_jni.cpp` | JNI entry points, Android USB fd handoff, screen/radio ownership and logging | Android JNI / native window |
| DSP | `native/dsp/`, CMake target `fpvdroid_dsp` | IQ front end, FM demodulation, sync/field tracking, PAL/NTSC colour and pixel-line rendering | Predominantly standard C++20; no Android APIs in the DSP target |
| Radio / acquisition | `native/radio/`, CMake target `fpvdroid_radio` | RTL8812BU stream ownership, USB bank queue, DSP/decode threads, tuning, gain, recording, same-adapter antenna diversity | Tied to `wifi-sdr`, `devourer`, libusb and platform thread/USB support |
| Rendering | `native/render/`, target `fpvdroid_render` when GLES is found | GLES 3 texture upload, view layout, front-buffer and display timing | GLES/EGL context supplied by host; renderer is not the decoder |
| Web host | `web/`, `web/CMakeLists.txt`, `web/fpvdroid_web.cpp` | Emscripten build, WebUSB/libusb bridge, worker and page presentation | Demonstrates a second host path; requires Emscripten, JSPI, pthreads, shared memory and COOP/COEP |
| Desktop tools | `native/tools/` | Replay, synthetic signal generation, live/simulated receiver and off-screen rendering | Useful for deterministic DSP and host-side integration |
| Tests | `native/tests/` and CTest targets in `native/CMakeLists.txt` | Decoder sync, weak signal, radio rules, scan, screen, spectrum, digital and Wi-Fi regression | DSP tests can run without physical RF hardware |
| External dependencies | `third_party/wifi-sdr`, `third_party/libusb`, `patches/` | USB/sample acquisition and platform integration | Pin exact gitlink revisions; audit patch provenance and licenses before modifying or redistributing |

Submodule gitlinks at the inspected commit:
- `third_party/wifi-sdr`: `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`
- `third_party/libusb`: `15a7ebb4d426c5ce196684347d2b7cafad862626`

#### Existing decoder and radio flow

1. `Radio::on_bank` copies USB banks into a bounded queue. The USB callback does not run DSP.
2. `Radio::dsp_loop` consumes banks, manages watch/scan/sweep mode and stream restarts, then `handle_watch` unpacks samples.
3. `Radio::new_front_end` creates one `FrontEnd` for the watched stream. `FrontEnd` owns one `Decoder`, one channel filter and its own DSP state.
4. Demodulated blocks pass through `DecodeQueue` to `Radio::decode_loop`, which calls `FrontEnd::decode`.
5. The internal `Decoder` tracks hsync, line PLL/flywheel, vertical sync and field rhythm. `close_line`, `VertSync`, `FieldRhythm`, `LineHold`, `SyncLevels`, colour/burst tracking and sample rings are all decoder-instance state.
6. `render_line` draws a decoded line into a field buffer. With the comb filter enabled, `LineSeparator` can defer the final row until neighbouring lines are available.
7. `row_drawn` knows when a field row is final and records its sample timestamp in `row_t`. Existing public output is `FrameSink`, with optional 32-row strips; there is no public final-line callback today.
8. The renderer consumes frame/strip updates. It is not part of sync recovery.

The present `Radio` owns one `FrontEnd` (`_fe`) and one watched stream. Its diversity combiner aligns and combines the two antenna paths from the same RTL8812BU adapter before decoding. It is not a multi-dongle fusion layer. A separate `Radio` / `FrontEnd` per physical receiver is the natural initial isolation boundary, subject to adapter-selection and USB acquisition work.

### FUSION ARCHITECTURE CONSTRAINTS

- **Independent flywheels are mandatory.** Each physical receiver must own its own `Radio`, `FrontEnd`, `Decoder`, hsync PLL/flywheel, vertical/field tracker, holdover/coast and reacquisition state. No shared sync loop, sync correction or lock state between receivers.
- **Registration is downstream of decoding.** Independent decoders have independent sample clocks and line phase. Their local line counters cannot be treated as globally equivalent. A registration stage must associate decoded field/line observations using timestamps, field parity/standard, line timing and measured horizontal active-video offset, while tracking drift and confidence.
- **Fusion granularity is spatial.** After line registration, choose a source for each small horizontal pixel region (initial sweep: 2, 4, 8 and 16 pixels). Copy complete decoded RGBX pixels from one receiver; do not blend independent composite waveforms or chroma values.
- **Quality context may exceed output granularity.** A selector may decide every 2–4 pixels while scoring a wider local neighbourhood, so a single noisy pixel does not cause rapid source toggling.
- **Line completion must be explicit.** A line is eligible for fusion only after its decoded pixels are final. In comb mode this can be delayed by the separator; the callback must originate after the final row draw, not merely when the source hsync closes.
- **Single-receiver path is the reference.** One receiver must preserve current output bytes, frame cadence, strips, and latency. Fusion must be opt-in and must not add buffering to the baseline.
- **No coherent-IQ assumption.** Ordinary RTL8812BU adapters are not known to share RF/sample clocks. IQ combining across independent dongles is out of scope unless hardware synchronization is demonstrated.

### VERIFIED RISKS / UNKNOWNS

- **Licensing blocker resolved:** PR #22 (`0f685e6371077f36babe6d857163fafd8fee0c18`) added the root GPLv2 license text, explicit `GPL-2.0-only` README declaration and expanded `THIRD_PARTY_NOTICES.md`. The source-backed audit in `agents/chatgpt-reviewer/results/019-licensing-provenance.md` reports GO for modifying the inherited decoder/DSP under GPL-2.0-only, with attribution and GPLv2 §2(a) modified-file notices preserved. This is a source/provenance audit, not a legal opinion. Keep third-party components under their own licenses and re-audit changed submodule pins/assets.
- **UP-001 remains PARTIAL / BLOCKED (PR #29):** all 51 CMake-selected Kestrel vendor C files have been inventoried (48 GPLv2, 3 BSD-3-Clause), and PR #29 preserves the three BSD paths and full notice. Follow-up tracing at the exact devourer pin confirms both 8852B and 8852C CMake options default ON; the target defines the corresponding BB/RF support macros, so both chip-specific precomp header groups are active alongside the common HALBB/HALRF groups. The recursive header include closure and per-header notice classification remain open; the 201 headers present in the vendor directories are not assumed to be the included set. The libusb LGPL-2.1 static-link distribution check is a separate release follow-up. This does not reverse PR #22's root GPL-2.0-only correction and is not a finding of incompatibility or non-compliance.
- The current web target is a useful portability proof for the DSP/radio host split, but it does not establish native Windows support.
- Multiple physical adapters need stable device enumeration/selection. Desktop `Radio::open(fd < 0)` currently asks the receiver layer for the first 8812BU; the Android path accepts an fd. A multi-adapter manager cannot rely on repeatedly opening the default first device.
- USB bandwidth, root-hub topology, host scheduling, RF isolation, per-adapter tuning/gain differences and thermal/CPU load need measurements with two actual adapters before four-adapter work.
- No FUS-001/FUS-002/FUS-003 result reports were available on `main` at this inspection. The existing dispatch board says its listed external tasks are prepared, not started. No agent execution or agreement is inferred here.

## IMPLEMENTATION

No application code changed in this task. This is a source-backed architecture and integration plan.

### Staged plan

| Stage | Work | Exit criteria |
|---|---|---|
| 0. Baseline and provenance | Preserve PR #22 root GPL-2.0-only correction; finish UP-001's transitive Kestrel header include-closure/notice check and track the libusb LGPL static-link release check | Root project license and source lineage documented; all 51 selected vendor C notices inventoried; actual included headers classified without flattening mixed licenses; distribution follow-up tracked |
| 1. Single-receiver instrumentation | Establish repeatable recordings, lock/recovery, CPU, memory, USB-drop and glass-to-screen latency measurements | Reproducible baseline on supported RTL8812BU hardware; current tests pass |
| 2. Decoder line interface | Add an optional final-line callback at the point a field row becomes final; expose pixels, width, field/line identity, standard/parity and sample timestamp; retain FrameSink unchanged | Existing decoder tests and output remain unchanged when callback is absent; callback lifetime and comb latency tested |
| 3. Two-receiver acquisition | Open and identify two physical adapters deterministically; run independent Radio/FrontEnd instances and bounded queues | Both streams remain stable; no cross-coupled sync state; per-adapter loss/restart diagnostics |
| 4. Cross-channel registration | Associate lines/fields by timestamp and observed raster; estimate horizontal offset and drift; confidence, holdover and reacquisition | Stable registration through realistic independent-clock drift and dropouts; bounded memory and latency |
| 5. Pixel-region selector | Add a pure decoded-pixel selector; test region widths 2/4/8/16, hard source copy, quality hysteresis and invalid-source fallback | Deterministic unit tests; one-source exact pass-through; measured latency/CPU overhead |
| 6. End-to-end two-receiver trial | Integrate line callback, registration and selector behind an opt-in mode | Replay evidence plus controlled RF test; no regression to single receiver |
| 7. Four-receiver decision | Scale only after two-receiver results justify it | USB topology, CPU, memory and quality/latency measurements support four inputs |

### Next implementation task (priority P0)

Implement an **optional decoded-line sink in the DSP layer**, not a pixel selector or radio rewrite yet. LIC-001 is complete and PR #22 is merged, so licensing is no longer the blocker for this scoped decoder change; preserve inherited attribution and add the GPLv2 §2(a) modified-file/date notice.

Suggested contract (names illustrative; settle after the decoder audit):
- `DecodedLine`: borrowed `const uint32_t *pixels`, `width`, `field_kind`, `field_line`, `VideoStd` identity, `LineTimes` or per-line sample timestamp, and quality/lock metadata.
- `LineSink`: synchronous callback on the existing decode thread; pixel memory valid only for the callback.
- Emit only after the row is final. In notch mode this is after `LineDrawer::draw`; in comb mode it is after `LineSeparator::draw` returns the row. `row_drawn` is the likely shared handoff point.
- Keep `FrameSink` and its strip behavior unchanged. The line sink is optional and absent by default.
- Do not expose the decoder's internal sample counter as a cross-device absolute line ID. Registration owns cross-device association.
- Add callback tests for PAL/NTSC, fields/woven mode, comb on/off, dropped/invalid lines and timestamp monotonicity.

Only after that contract is reviewed should the pixel-region selector be implemented as a separate pure-DSP component. This avoids prematurely binding selection logic to a frame-strip API or to a not-yet-final line.

## TESTS

- Source inspection only; no build or test command was run in this task.
- Relevant existing regression targets identified: `kp_decoder_tests`, `kp_weak_signal_tests`, `kp_radio_tests`, plus the complete CTest suite.
- Required future commands on a configured desktop build: `cmake --build <build-dir> --parallel` and `ctest --test-dir <build-dir> --output-on-failure`.
- Hardware validation is not claimed.

## CONCERNS

1. LIC-001 is complete for the audited application/DSP lineage and declared dependencies. Re-audit any new dependency, submodule pin, bundled asset or upstream code import; do not infer its license from the project-level GPL declaration.
2. A line callback must not expose a row before comb dependencies make it final.
3. `row_t` is currently recorded at row completion from the newest sample used; use this as a source timestamp, not as proof of cross-receiver raster identity.
4. The current two-antenna combiner is a different problem from independent-dongle video fusion.
5. The web and Android builds list DSP sources separately; any new DSP source must be added to both CMake source lists (and any other host target) or the build matrix will diverge.

## HANDOFF

- FUS-001 decoder/line-interface audit should be completed first; its Codex order is on `fusion/agent-task-dispatch` and awaits execution/result PR.
- FUS-002 should specify registration and drift handling using the actual line callback contract, not frame callbacks. It remains downstream of FUS-001's verified metadata/lifetime contract.
- FUS-003 should define quality scoring and region selection independently of receiver acquisition and line registration. It should consume the registered-line contract and must not implement alignment.
- Keep all three tasks read-only until their findings are reviewed. Then implement the optional line sink in a separate focused PR.
- This report is PARTIAL because the external audit reports and hardware measurements are not yet available.


## STATUS REFRESH — 2026-12-09 21:06 CET

### Verified repository state
The following orchestrator deliverables have been submitted as open pull requests and remain outside `main` pending independent review:

| Work package | Pull request | Current gate |
|---|---:|---|
| FUS-001 decoder line interface | #24 | Review callback location, comb-delayed row finality, timestamp semantics and buffer lifetime |
| FUS-002 cross-channel registration | #25 | Provisional until FUS-001 contract is accepted; review field association, drift and uncertainty gates |
| RT-001 multi-adapter runtime | #26 | Review USB device identity, Android fd recovery, queue bounds and host resource estimates |
| HW-002 video path / latency | #27 | Review queue/copy boundaries, timestamp semantics and measurement protocol |
| UP-002 multi-receiver feasibility | #28 | Review payload/URB estimates and two-adapter acceptance gates |

HOST-001 (#21) remains a reviewer-owned dependency; no completed report or corresponding PR was found in the repository state checked for this refresh. PR #18 remains the integration-plan PR. The licensing prerequisite is complete through merged PR #22.

### Updated integration gate
1. Obtain independent review of PRs #24–#28; do not treat an open PR as an accepted design.
2. Resolve FUS-001 first. Its final-row callback and metadata/lifetime contract is the prerequisite for registration and line-level fusion.
3. Reconcile FUS-002 against the accepted FUS-001 contract. Keep field/line association separate from horizontal active-video registration; never feed registration corrections into decoder-local flywheels.
4. Review RT-001 and HOST-001 together before implementing multi-adapter acquisition. Preserve one-Radio-per-device isolation and prove two-device operation before four-device work.
5. Only after these gates pass, implement the optional completed-line sink behind an opt-in interface. Then implement registration and pixel-region selection as separate components.
6. Keep the existing single-receiver output path unchanged and use it as the regression/latency reference.

No application source has been changed by this refresh. No build, test, replay, optical latency measurement or physical multi-adapter test is claimed.


## REVIEW FEEDBACK POSTED — 2026-12-09

Independent-contract review notes have been posted to the open PRs:

- **PR #24 / FUS-001:** clarify that LineInfo::ls is the decoder's tracked line-grid coordinate (PLL-smoothed / holdover-capable), not necessarily a raw measured hsync edge; capture lock/holdover flags at the original line event; carry the final line's colour-valid flag through the comb separator; define the inclusive/exclusive sample-time convention for blk_end and t_end.
- **PR #25 / FUS-002:** consume the corrected line-origin semantics and preserve source-time separately from callback/draw-completion time; establish field pairing from observed row/field transitions and cadence, never local sequence-number equality; preserve ambiguity when initial parity cannot be resolved; document the equal-pixel-period assumption in the simplified horizontal transform.

These comments are recorded on GitHub as review comments (PR #24 review 6268332232; PR #25 review 6268332766). They are not approvals. The design PRs remain open and require resolution before implementation.

### Current implementation gate
Do not start a fusion scheduler or pixel selector against the current provisional metadata. First settle the four FUS-001 metadata semantics above. Once accepted, implement the optional line callback as a small DSP-only change with:
- no callback by default and byte-identical existing FrameSink output;
- one shared final-row handoff for notch and comb paths;
- original per-line metadata preserved through LineSeparator;
- bounded, non-blocking consumer ownership (copy into a fixed-capacity slot; never retain the borrowed row pointer);
- PAL/NTSC comb-delay and field-rollover tests.

This review did not modify application source and did not run builds or tests.


## REVIEWER DELIVERABLES DISCOVERED — 2026-12-09

The reviewer queue has now produced three additional open, unmerged documentation PRs. These are deliverables available for integration, not evidence that the underlying hardware or runtime has been validated:

| Work package | Pull request | Integration status |
|---|---:|---|
| UP-001 upstream/provenance audit | #29 | PARTIAL / BLOCKED; all 51 selected C sources inventoried (48 GPLv2, 3 BSD-3-Clause); actual include closure/header notices remain open; libusb LGPL static-link check separate |
| HW-001 RTL8812BU adapter feasibility | #30 | Submitted; CF-924AC V2 remains conditional pending exact VID:PID / board enumeration; BL-M8812EU2 is not a drop-in for the current 8812BU path |
| TEST-001 replay/regression strategy | #31 | Submitted; useful test/CI plan, but no build or test run is claimed |

The reports explicitly distinguish source/manufacturer evidence from unknowns and do not claim physical adapter enumeration, RF testing, native build validation or CI execution. PRs #29–#31 remain open and are not yet part of `main`.

HOST-001 (#21) is still a reviewer-owned dependency; no corresponding PR was present in the open-PR snapshot used for this update.

### Revised sequencing and next action

1. Keep FUS-001 (#24) as the immediate blocker. Its review comments on tracked line-grid origin, event-time metadata capture, delayed comb colour validity and sample-time convention must be resolved in the report before any callback implementation.
2. Keep FUS-002 (#25) provisional until FUS-001 is settled; its registration model must consume source-line time and preserve ambiguous field pairing rather than infer identity from local counters.
3. Review the newly submitted UP-001, HW-001 and TEST-001 reports; integrate only verified findings. The HW-001 conditional adapter result and UP-002 study must be reconciled before hardware purchase or multi-adapter implementation.
4. RT-001 (#26) and HOST-001 (#21) must be reconciled before multi-adapter runtime implementation.
5. TEST-001 provides a path to deterministic regression, but the next code change remains gated on a reproducible build and a specific test for the callback contract.

No source implementation, build, CTest run, replay, RF measurement or hardware validation was performed by this status update.


## ORCHESTRATOR STATUS UPDATE — 2026-12-09 21:35 CET

### Reviewer deliverables now present
The open reviewer-owned PR set now includes:
- **#32 HOST-001:** Raspberry Pi 5 host portability and resource budget (documentation-only; no Pi 5 build, benchmark, USB test, power measurement or thermal soak).
- **#33 FUS-003:** pixel-region selector and colour-safe scoring (documentation-only; no replay build or multi-receiver test).

These reports are submitted, not merged or accepted. Their estimates and proposed gates must not be presented as measured runtime capability.

### FUS-001 / FUS-002 review corrections committed
The orchestrator branches now contain revisions addressing the initial independent review findings:
- **FUS-001 branch `orchestrator/fus-001`, commit `d5f40fed9b21f930fda36c7b8830f8301222c40c`:** identifies `LineInfo::ls` as a tracked PLL/holdover line-grid coordinate; corrects the exclusive `blk_end` / last-sample `blk_t` indexing convention; requires event-time capture of lock/holdover and colour validity through comb delay; adds decoder-instance and input-stream generation tokens to the proposed record.
- **FUS-002 branch `orchestrator/fus-002`, commit `4a8e04353c85a97391c98b842fbb5a52777c13c4`:** uses the general pixel-period-ratio horizontal transform and explicitly preserves unresolved field-pair ambiguity instead of resolving it by local counters or nearest timestamp.

These are documentation revisions only. They do not establish that the proposed callback ABI is accepted, calibrated or implemented. The PRs remain open pending independent re-review.

### Revised next gates
1. Re-review the revised PR #24 and PR #25 against the correction commits; FUS-001 remains the contract gate.
2. Reconcile FUS-003 (#33) with the corrected FUS-001/2 metadata. In particular, output RGB rail occupancy must not be treated as a direct ADC/RF clipping detector; preserve burst/colour metadata from the original line event.
3. Reconcile HOST-001 (#32) with RT-001 (#26) and the adapter feasibility work before implementing the Linux/Pi host or scaling receiver count.
4. Keep the existing single-receiver output byte-identical when any optional line callback is absent. Do not begin scheduler/selector implementation until FUS-001 and FUS-002 contracts are accepted and a bounded deterministic replay gate exists.

No application source has been changed. No builds, tests, replay runs, or hardware measurements are claimed by this update.

## ORCHESTRATOR STATUS REFRESH — 2026-12-10 08:00 CET

This refresh records the current open pull-request state after the latest work session. It does not treat open PRs or self-authored assessments as independent approvals.

### Current deliverables and gates

| Area | PR | State / evidence | Next action |
|---|---:|---|---|
| Agent allocation | #23 | Open; defines Orchestrator + Reviewer execution path | Independent review; keep as the canonical allocation model |
| FUS-001 line interface | #24 | Open; source audit only; no review comments currently attached | Reviewer must verify delayed comb-row identity, final-row rollover, metadata capture, timestamp semantics and borrowed-buffer lifetime |
| FUS-002 registration | #25 | Open; timestamp indexing correction recorded in the PR conversation on 2026-12-10 | Re-review corrected source-time formula and field-pair ambiguity; remains provisional on #24 |
| RT-001 runtime | #26 | Open; design-only; one-Radio-per-device architecture proposed | Review stable USB identity, Android fd recovery, queue age, URB memory and isolation |
| HW-002 latency | #27 | Open; audit/protocol only | Review source timestamp vs row-completion and callback-arrival semantics |
| UP-002 feasibility | #28 | Open; arithmetic estimates and staged two-receiver experiment only | Review packed-bank payload and transfer-memory assumptions; no hardware capability claim |
| UP-001 provenance | #29 | PARTIAL / BLOCKED; all 51 vendor C source notices inventoried (48 GPLv2, 3 BSD-3-Clause); actual include closure/header notices remain open | Do not call audit complete until included headers are classified and distinct notices preserved |
| HW-001 adapter feasibility | #30 | Open; CF-924AC V2 remains conditional pending exact USB enumeration | Do not recommend purchase until exact VID:PID/board revision is confirmed |
| TEST-001 strategy | #31 | Open; design-only; existing replay tools identified | Convert deterministic cases into executable regression work after callback contract is accepted |
| HOST-001 Pi 5 | #32 | Open; estimates only, no Pi 5 build or benchmark | Reconcile with RT-001; hardware and thermal validation still required |
| FUS-003 selector | #33 | Open; design-only; RGBX/colour-boundary constraints identified | Reconcile against final FUS-001/2 contracts; no selector implementation yet |
| FUS-001 replay tests | #34 | Open; deterministic test design only; generation-boundary cases added | Review exact timestamp indexing, block-size invariance, delayed comb-row metadata and stale-record rejection |
| Optional Claude roles | #35 | Draft PR; Claude 1/2 advisory only and explicitly non-blocking | Independent review/merge; neither role is an execution dependency |
| Native PR CI | #36 | Open; first Ubuntu 24.04 hardware-free native configure/build/CTest run passed | Independent review before merge; radio-dependent, Android, USB and RF validation remain separate |

### Current technical direction

1. Preserve one independent `Radio` → `FrontEnd` → `Decoder` per physical receiver. The decoder's existing horizontal flywheel/PLL, vertical sync, field rhythm and holdover state remain local; do not introduce a shared fusion flywheel.
2. Keep acquisition and decoder threads isolated. A downstream coordinator may own matching and selection, but may not block decoder callbacks or feed registration corrections back into local sync loops.
3. Publish only completed RGBX rows. In comb mode the callback must identify the delayed middle row whose pixels were actually written, not the newest comb input row.
4. Keep source-line timing, row-completion timing and callback-arrival timing as separate measurements. The candidate tracked-grid timestamp is `blk_t - ((blk_end - 1) - ls) / fs`; it is not a calibrated physical hsync timestamp.
5. Associate fields/rows using observed transitions, parity, standard, row identity and timestamp uncertainty. Preserve ambiguous candidate associations; never equate local sequence counters or choose nearest timestamp alone.
6. Start with a two-receiver experiment and a whole-source fallback. Four receivers remain gated on measured USB topology, transfer allocation, CPU, queue age, drop rate and thermal margin.

### Execution plan — next concrete work

- **P0:** obtain independent review of #24 and #34 together. Resolve the exact line-record and test contract before changing decoder source.
- **P1:** once that contract is accepted, implement only the optional completed-line callback and metadata propagation through `LineSeparator`; keep it disabled by default and prove the existing `FrameSink` output is unchanged.
- **P2:** implement synthetic PAL/NTSC callback tests, including NTSC one-line and PAL two-line comb delay, final-row drain, epoch invalidation, block-size invariance and source-time indexing.
- **P3:** complete the two-adapter runtime admission experiment before enabling multi-source fusion on hardware.
- **P4:** implement registration and pixel-region selection as separate downstream components after their contracts and replay gates pass.

### Non-blocking external contributions

Claude 1 may provide bounded hardware/synchronization research and Claude 2 may provide bounded upstream/licensing research under PR #35. Their token availability, completion and review are not dependencies. Orchestrator continues P0–P4 regardless; Reviewer remains the independent review path.

### Evidence boundary

The above is repository-state and source-design work. No application source changes, native builds, CTest runs, replay execution, physical USB/RF measurements or Pi 5 benchmarks are claimed by this refresh.


## ORCHESTRATOR STATUS REFRESH — 2026-12-10 08:05 CET

### Native PR validation gate

Opened PR #36, `ci/native-ctest-pr`, adding `.github/workflows/native-tests.yml`:
- Runs on pull requests, pushes to `main`, and manual dispatch.
- Configures the existing `native/CMakeLists.txt` with `FPVDROID_RADIO=OFF`, avoiding USB hardware, wifi-sdr/devourer submodules and Android release-signing secrets.
- Builds the native CMake targets and runs registered CTest cases with per-test and job timeouts.
- Leaves the existing signed Android release workflow unchanged.

This is a hardware-free regression gate, not a substitute for radio-dependent, Android, USB, RF or display validation. The first GitHub Actions run (#48500660868) completed successfully on Ubuntu 24.04: CMake configure, native build and all registered CTest cases passed with `FPVDROID_RADIO=OFF`. Radio-dependent targets guarded by `FPVDROID_RADIO` remain outside this job.

### Current action order

1. **CI:** obtain independent review of #36, then merge only after review; retain the successful hardware-free run as a narrow native regression gate, not as evidence for radio-dependent or Android builds.
2. **Fusion contract:** continue independent review of #24 and #34 together. The completed-line callback must preserve the delayed comb middle row's event-time metadata and distinguish source-line time from row-completion time.
3. **Implementation:** only after FUS-001 contract acceptance, implement the optional callback and deterministic PAL/NTSC tests; preserve callback-disabled output.
4. **Runtime:** validate two independent receivers before scaling to four; no physical adapter/USB test is claimed by #36.

No application source was modified in this CI change. The workflow's first hardware-free native run passed; no radio-dependent, Android, USB, RF or multi-receiver validation is claimed.


## Status refresh — 2026-12-10 08:06 CET

- **PR #36 native CI:** first GitHub Actions run #48500660868 completed successfully. CMake configure, native build and all registered hardware-free CTest tests passed. This validates the current `FPVDROID_RADIO=OFF` native test path on Ubuntu 24.04; it does not validate radio-dependent targets, Android, USB hardware, RF reception, or multi-receiver timing.
- **PR #34 test-plan review follow-up:** added deterministic tests for runtime-owned decoder-instance and input-stream generations. They explicitly cover a discontinuity with unchanged `stream_epoch`, decoder replacement with restarted local counters, equal local counters across distinct decoder instances, and invalidation ordering.
- **Fusion gate:** the FUS-001 completed-line callback remains unimplemented pending independent acceptance of PR #24's delayed-row metadata and timestamp contract. The generation tokens are owned by the runtime, not generated from decoder-local counters.
- **Next sequence:** obtain independent review of PR #24 and updated PR #34; then implement the callback and executable synthetic tests behind the accepted contract; retain two-receiver synchronization and hardware validation as later gates.


## Status refresh — 2026-12-10 08:10 CET

- **UP-002 / PR #28:** corrected the pinned wifi-sdr URB-depth interpretation: 256 transfers at >=20 MS/s (including 8812BU), 64 at lower rates / other applicable configurations. Updated the posted-memory table for 1/2/4 adapters and clarified that each 8-byte packed word is one complex sample slot containing packed path data, not 8 bytes per antenna path. Added RF-split calibration fields for cable/splitter differential delay and per-adapter tuning offsets.
- **HW-002 / PR #27:** explicitly separates source/sample time, row-completion time, completed-line callback arrival, and display-present time. Queue duration figures are labelled maximum representable backlog, not normal steady-state residence.
- **Validation:** documentation-only updates; no source build, replay or hardware test was run.


## CI follow-up — 2026-12-10

- **PR #36 native CI expansion:** added a second Ubuntu 24.04 job that builds the hardware-free native test suite in Debug with AddressSanitizer, UndefinedBehaviorSanitizer and leak detection. The existing Release job remains unchanged; Android release signing remains isolated from PR workflows.
- **Current run:** GitHub Actions run [#48502088322](https://github.com/Piroman1200/Analog-SDR-FPV/actions/runs/48502088322) has completed configuration and compilation for both jobs. The Release CTest and ASan/UBSan CTest steps were still running at the time of this refresh; no result is claimed yet.
- **Review status:** PR #36 has no independent review recorded. PRs #24 and #34 also have no independent approval; the comments currently visible are author-side review notes and must not be counted as independent acceptance.
- **Implementation gate unchanged:** do not implement the completed-line callback until an independent reviewer accepts the delayed comb-row metadata, event-time flag capture, exclusive-end timestamp convention and runtime-owned stream/decoder generation contract.
- **Evidence boundary:** CI covers only the hardware-free `FPVDROID_RADIO=OFF` native target set. It does not validate radio-dependent targets, Android, USB, RF reception, real receiver restarts or cross-receiver timing.


## CURRENT PROJECT DIRECTION — 2026-12-10 (supersedes earlier host/topology assumptions)

The initial prototype target has been narrowed since the original integration plan was written:

- **Host:** Android. Raspberry Pi 5 / Linux host work is deferred and is not an acceptance prerequisite for the first fusion prototype.
- **USB topology:** one host-facing USB dongle/device, not two independent USB dongles.
- **Fusion inputs:** two independent receiver/video channels exposed through that one host-facing device. The two channels still require independent decoder/synchronization state and downstream registration; sharing one USB transport does not imply shared sample clocks, line phase, or raster identity.
- **Prototype scope:** demonstrate stable two-channel line registration and pixel-region selection on Android with this single-dongle topology. Four-channel support and multi-dongle acquisition remain future work, only after the two-channel prototype is measured.
- **Latency/compute:** prioritize low-latency, bounded-memory processing. Do not introduce full-frame waits or make a high-compute host mandatory.

This supersedes earlier Stage 3/7 wording that made two physical adapters, Raspberry Pi 5, or four-adapter feasibility appear to be prerequisites for the first prototype. Keep the architecture's decoder isolation and no-cross-flywheel-feedback rules: the two logical channels each retain their own decoder timing state, while matching/fusion occurs downstream.

### Revised staged execution

| Stage | Work | Exit criteria |
|---|---|---|
| A. Android single-channel baseline | Build/run the existing Android path and capture repeatable single-channel latency/drop diagnostics | Existing one-channel display remains the byte/cadence/latency reference |
| B. Two logical channel ingest | Expose both receiver channels from the single host-facing USB device to separate processing paths | Both channels are independently observable, timestamped and bounded; no assumption of two USB devices |
| C. Completed-line contract | Accept FUS-001 metadata/lifetime and deterministic replay requirements before adding the optional final-line callback | Correct delayed comb-row identity, source-time semantics, runtime-owned generation tokens and callback lifetime are testable |
| D. Cross-channel registration | Implement FUS-002 against the accepted line contract; estimate relative timing/offset/drift without decoder feedback | Synthetic/replay tests establish field pairing, ambiguity handling, drift and reacquisition |
| E. Pixel-region fusion | Implement FUS-003 as a downstream hard RGBX source selector | Deterministic region tests, source fallback and single-channel exact pass-through |
| F. Android prototype validation | Measure latency, queue age, memory and CPU with both logical channels on the target Android device | Stable two-channel prototype with bounded latency/memory and no single-channel regression |
| G. Expansion decision | Consider additional channels or multi-dongle hosts only after stage F | Evidence justifies the added USB/CPU/thermal complexity |

### Current work-package state and blockers

- **FUS-001 / PR #24:** design audit only; callback implementation remains blocked on independent acceptance of the completed-line metadata, event-time capture, timestamp and borrowed-buffer contract. Its report now includes the known demodulator filter-delay caveat; replay confirmation is still required.
- **FUS-002 / PR #25:** provisional design only. It must consume the corrected FUS-001 source-time semantics, retain unresolved field-pair ambiguity, and size line queues from measured completed-line callback skew (including comb delay and scheduling), not source timestamp skew alone.
- **FUS-003 / PR #33:** provisional selector design; must remain downstream of accepted line registration and must not infer ADC/RF clipping from RGB output rail occupancy.
- **FUS-001 replay plan / PR #34:** design-only. Convert its deterministic timestamp, comb-delay, generation-boundary and stale-record cases into executable tests before implementation is considered validated.
- **Native CI / PR #36:** hardware-free native test coverage is useful but does not validate Android, USB, RF, or two-channel timing. Preserve that evidence boundary.
- **UP-001 / PR #29:** remains partial until the actual Kestrel header include closure and notices are classified; the separate libusb LGPL static-link distribution check remains a release follow-up.

### Immediate execution order

1. Obtain independent acceptance of FUS-001 (#24) and its replay contract (#34).
2. Keep FUS-002 (#25) and FUS-003 (#33) provisional until they are reconciled with the accepted line contract.
3. Implement the optional completed-line callback and deterministic PAL/NTSC tests, with the callback disabled by default and existing FrameSink output unchanged.
4. Connect the two logical channels from the single host-facing USB device on Android; measure queue age, end-to-end latency, CPU and memory.
5. Implement registration and pixel-region selection as separate downstream stages, then validate the two-channel prototype.
6. Revisit multi-dongle, Raspberry Pi/Linux and 4-channel work only after the Android prototype has passed measured acceptance gates.

### Repository synchronization note

At this refresh, the PR #18 branch is 19 commits ahead of its merge base and 5 commits behind current `main` (diverged). This report update does not resolve that branch divergence. Before merge, rebase or otherwise reconcile the documentation branch against current `main`, then verify that no newer source-backed findings or project-direction changes were lost. PR #18 remains draft; this refresh is documentation only, with no application source change, build, replay or hardware validation.


## ORCHESTRATOR STATUS REFRESH — 2026-12-10 (latest repository check)

This refresh supersedes older status snapshots above where they conflict. Statuses below were checked against GitHub PR metadata during this update. An open PR is a submitted deliverable, not an accepted design.

### Current work-package state

| Work package | PR | Repository state | Current gate |
|---|---:|---|---|
| Agent allocation | #23 | Open, unmerged | Independent review; use current Orchestrator/Reviewer workflow |
| FUS-001 completed-line contract | #24 | Open, unmerged; head `160b1cdfb2a0640d02789f6aca6dbb37c48fa25f` | Timestamp midpoint correction has been added to the report and PR discussion. Still requires independent review and PAL/NTSC replay verification; no callback implementation is authorized yet |
| FUS-002 registration | #25 | Open, unmerged; head `d103acc61f5ce0b3464b2b23d4dba574fa75121a` | Provisional on accepted FUS-001 semantics; preserve field ambiguity and separate source-line time from callback/row-completion time |
| RT-001 runtime design | #26 | Open, unmerged | Design review; first prototype uses two logical channels from one host-facing USB device, not two independent dongles |
| HW-002 latency protocol | #27 | Open, unmerged | Protocol only; no Android latency or target-device measurements |
| UP-002 receiver feasibility | #28 | Open, unmerged | Feasibility estimates only; no physical two-adapter test, and multi-dongle topology is deferred for the first prototype |
| UP-001 vendor provenance | #29 | Open, unmerged; partial | 51 selected C sources inventoried (48 GPLv2, 3 BSD-3-Clause); actual transitive header include closure/notices remain unresolved. libusb LGPL static-link distribution review is separate |
| HW-001 adapter feasibility | #30 | Open, unmerged | Adapter recommendation remains conditional on exact board revision and USB enumeration |
| TEST-001 replay strategy | #31 | Open, unmerged | Test plan only; executable callback/replay tests remain to be implemented after contract acceptance |
| HOST-001 host portability | #32 | Open, unmerged | Pi/Linux host is deferred from the Android first prototype; no Pi 5 build or benchmark |
| FUS-003 pixel selector | #33 | Open, unmerged | Provisional on FUS-001/002; no selector implementation or multi-channel replay validation |
| FUS-001 replay contract | #34 | Open, unmerged; head `1c274c92e3ad799bd6d527995554b93a57c5f671` | Deterministic test design only; must become executable and validate delayed comb metadata, generations and timestamp indexing |
| Native hardware-free CI | #36 | Open, unmerged; head `b73beabdca8df97c003f7664f9ea93dd0bc9a955` | Release and ASan/UBSan hardware-free native jobs passed on the recorded run; this does not validate Android, radio-dependent targets, USB, RF or two-channel operation |

PR #21 was not found as a pull request in the latest metadata lookup; HOST-001 is represented by PR #32. Do not retain older wording that treats #21 as an active PR or says HOST-001 has no submitted report.

### Current FUS-001 timestamp note

The FUS-001 report now distinguishes the discriminator interval midpoint from the newer sample index. For the current 20 MS/s discriminator output, the estimate includes a 0.5-sample (25 ns) midpoint term, separately from the halfband/ChannelFilter group delay. The equation is expressed from the last raw-IQ sample and subtracts the pipeline delay once. This is a timestamp convention correction, not a measured calibration; replay verification at both 20 and 40 MS/s is still required.

### Current prototype direction and execution gates

The first prototype remains Android, one host-facing USB device, and two independent logical receiver/video channels. Each channel must retain independent decoder and synchronization state. Raspberry Pi/Linux, independent-dongle acquisition and four-channel scaling remain deferred.

1. Obtain independent acceptance of #24 and #34 together. The latest comments on #24 are author-side review notes, not independent approval.
2. Reconcile #25 and #33 against the accepted FUS-001 metadata and replay contract.
3. Implement the optional completed-line callback only after those contracts are accepted. Preserve callback-disabled FrameSink output and carry the exact delayed comb-row metadata.
4. Connect both logical channels on Android and measure queue age, end-to-end latency, CPU, memory and drop/reacquisition behaviour.
5. Keep registration and pixel-region selection as separate downstream stages. Do not feed registration corrections into either decoder's local flywheel.

### Branch synchronization and evidence boundary

The current PR #18 branch `agent/orch-001-fusion-integration-plan` compares with `main` as **21 commits ahead and 5 behind**, diverged from merge base `c2c5d0d060855c08531a22630836767050178534`; current `main` is `ac67c50977622743abee74ae7742a9608c75d617`. This update does not rewrite or force-push that branch. PR #18 remains draft and requires a deliberate rebase/reconciliation before merge.

This refresh changes documentation only. No application source, Android build, replay, USB/RF test, or physical two-channel measurement was performed.


## ORCHESTRATOR STATUS REFRESH — 2026-12-10 15:00 CET

This section supersedes the older status snapshots above where they conflict. The historical notes are retained as an audit trail; open PRs are not treated as accepted work, and merged documentation is not treated as hardware validation.

### Current integration state on main

Baseline: `main` at `583f7568573a8f9ddc12696cd0b379c67b309855`.

| Work package | Current GitHub state | What is actually established | Remaining gate |
|---|---|---|---|
| LIC-001 | PR #22 merged | Root GPL-2.0-only declaration and notices are present | Continue preserving third-party notices and modified-file attribution |
| FUS-001 design | PR #24 merged; issue #14 completed | Decoder-local sync/field state and the proposed final-row interface contract are documented | The implementation is separate: PR #49 / issue #45 |
| FUS-002 design | PR #25 merged; issue #15 completed | Downstream line/field association and horizontal registration design is documented | Replay and Android two-source measurements remain unproven |
| HW-002 | PR #27 merged; issue #3 open | Source-backed pipeline map, queue/copy inventory and reproducible latency protocol are documented | Controlled current-hardware baseline still requires a physical test run |
| UP-002 | PR #28 merged; issue #6 open | Single-dongle/two-source architecture options and feasibility constraints are documented | No bridge has yet been proven to expose two independent simultaneous streams on the target Android host; PR #54 is still draft |
| RT-001 | PR #26 merged; issue #20 reopened/deferred | Multi-adapter supervision design is documented | Phase 2 only; do not implement before Phase 1 single-device/two-source proof |
| HW-001 / TEST-001 / HOST-001 | PRs #30, #31 and #32 merged | Adapter feasibility, replay strategy and host-portability reports are available | Their hardware/build/resource claims remain conditional where no physical test was run |
| UP-001 | PR #29 open | Selected Kestrel C-source notice inventory and partial header trace are recorded | Recursive active header include closure and libusb LGPL-2.1 static-link release check remain open |
| FUS-004 + FUS-005 implementation | PR #49 open, draft | Timestamp helper and optional completed-line callback are implemented on the PR branch; Release CTest passed on the recorded head | ASan/UBSan was still running at this refresh; independent review and exact-head sanitizer pass are required |
| Dual-CVBS bridge qualification | PR #54 open, draft | Candidate comparison is documented | Independent simultaneous UVC stream descriptors and Android-host validation remain absent |
| FUS-003 selector design | PR #33 closed without merge | No accepted selector design is recorded on main from that PR | Reviewer-owned task; reconcile against accepted FUS-001/FUS-002 contracts before implementation |

### Sequencing decisions

1. Keep #3 open until a controlled single-adapter latency baseline is actually measured. The README's historical 13 ms / 22 ms result remains a reported result, not a new measurement.
2. Keep #6 open and hardware-blocked. Do not recommend buying a bridge based on input count or marketing claims; require descriptors and a concurrent two-stream capture on the target Android host.
3. Treat #14 and #15 as completed design deliverables. Their implementation/validation gates are tracked separately and are not implied by closing the design issues.
4. Keep #49 draft until its exact head passes Release and ASan/UBSan and receives independent review. The callback remains additive, decoder-thread synchronous, and borrowed-row lifetime must not be extended by consumers.
5. Keep #54 draft until the decisive bridge interface and simultaneous-stream evidence is obtained.
6. Keep #20 deferred to Phase 2. Do not spend Phase 1 effort on 2–4 USB adapters or Raspberry Pi deployment.
7. Do not start a pixel selector/scheduler until the line callback contract is accepted and registration has replay evidence. Preserve independent per-receiver flywheels and never feed cross-channel corrections into decoder PLLs.

### Validation boundary

At this refresh, no new physical RF test, dual-CVBS bridge capture, optical latency run, or Android device benchmark was performed. CI status is time-dependent and must be checked against the exact PR head before approval or merge. This document records repository state and task sequencing only; it is not a claim of hardware readiness.
