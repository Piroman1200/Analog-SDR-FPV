# RT-001 — Multi-adapter runtime and independent stream supervision

- **TASK ID:** RT-001
- **STATUS:** PARTIAL — architecture and source audit complete; device discovery, host admission control and 2/4-adapter validation remain open.
- **Baseline:** `main` at `ac67c50977622743abee74ae7742a9608c75d617`
- **Submodule baseline:** `third_party/wifi-sdr` at `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`
- **Branch:** `orchestrator/rt-001`
- **Scope:** Read-only runtime design. No application source changes.

## 1. Verified current architecture

### One `Radio` is one physical adapter

`Radio` is explicitly documented as one RTL8812BU plus one DSP thread. It owns:

- one `std::unique_ptr<wsdr::Receiver> _rx`;
- one receiver-bank queue `_q` and reusable bank pool `_pool`;
- one DSP thread `_dsp`;
- one analog `FrontEnd` (`_fe`) and one decode queue `_decq`;
- one decoder thread `_decoder`;
- one `FrameGate`, one mode epoch, one watch configuration, one diversity combiner and one set of stream counters.

See `native/radio/radio.h:1-4, 144-159, 200-250`.

`Radio::open()` constructs one `wsdr::Receiver`, starts one DSP thread and one decode thread, then starts the receiver's own stream worker. `Radio::close()` stops and joins those workers and clears that instance's queues and decoder. See `native/radio/radio.cpp:69-71, 88-140, 142-172`.

The receiver callback `on_bank()` copies the bank and its metadata into that Radio instance's bounded queue. It deliberately does no DSP work on the USB stream thread. See `native/radio/radio.cpp:174-204` and submodule `src/receiver.h:8-14`.

### Existing queue and failure behaviour

- Radio bank queue: `_qcap = 512`, documented as approximately 100 ms at 40 MS/s (`native/radio/radio.h:269-283`).
- Decode queue: `DecodeQueue::kCap = 128`, documented as approximately 26 ms at 40 MS/s. On overflow, the oldest block is dropped and its `gap` flag is propagated (`native/radio/decode_queue.h:24-42`; `native/radio/thread_queue.h:20-45`).
- DSP loop checks receiver status and marks the Radio dead when the receiver stops; it does not transparently construct a replacement receiver in that path (`native/radio/radio.cpp:352-388`).
- Stream generation/sequence changes mark gaps. A new analog `FrontEnd` is created when rate or shift changes; a restarted stream can retain the decoder and re-phase (`native/radio/radio.cpp:515-535, 602-634`).
- If 40 MS/s cannot keep up, `FallbackPolicy` can retune the watch to 20 MS/s and reset the decoder (`native/radio/radio.cpp:537-556`).
- Each Radio instance measures its own DSP and decode load and has its own queue-drop counters and status (`native/radio/radio.cpp:426-436`; `native/radio/radio.h` status and counters).

### Existing two-path diversity is not multi-adapter fusion

The current `combine_antennas()` path unpacks path A and optional path B from the same bank and passes them through one `Combiner`. It is antenna-path diversity within one receiver, not independent USB adapters or decoded-pixel fusion (`native/radio/radio.cpp:321-343, 636-674`; `native/radio/radio.h` `_paths`, `_diversity`, `_combiner` members).

## 2. Device selection: current gap and available upstream support

The current public method is `Radio::open(int fd)`. It calls:

`rx->open(wsdr::kPid8812bu, s, -1, {}, fd)`

See `native/radio/radio.cpp:88-100`.

In the pinned wifi-sdr submodule, `wsdr::Receiver::open(pid, settings, bus, port, sys_fd)` already supports selecting one of several identical adapters by USB bus and port path, or opening the adapter behind an Android usbfs fd (`src/receiver.h:121-131`). The implementation saves the selected bus/port for later re-open (`src/receiver.cpp:87-124`).

**Gap:** desktop `Radio::open(-1)` passes bus=-1 and an empty port, which means “any” adapter. Repeating that call for multiple Radio instances does not provide a stable distinct-device assignment.

**Required extension:** expose an explicit adapter locator to `Radio::open()`:
- Linux/desktop: stable USB bus + port path, not “first matching VID/PID”;
- Android: the already-granted per-device fd, plus Android device identity for lifecycle and permission recovery.

Do not change the pinned wifi-sdr submodule unless the existing selector proves insufficient. Preserve the exact submodule commit and licensing boundary.

## 3. Recommended runtime architecture

### Keep acquisition and decoding isolated per adapter

Use one independent `Radio` instance per physical receiver as the first implementation. Do not put multiple `wsdr::Receiver` objects behind one shared DSP/decode queue.

A thin `MultiReceiverCoordinator` should own:

- stable adapter identity and discovery;
- a collection of per-adapter Radio workers;
- shared user intent (target frequency, analog mode, requested sample-rate policy);
- per-device state and health;
- the downstream completed-line fusion coordinator;
- aggregate status for the UI.

Each `Radio` remains responsible for its own:
- receiver open/close and stream callback;
- bank queue, DSP and decode thread;
- `FrontEnd` / decoder state;
- tune, gain, rate fallback, stream restart and device-local status.

The coordinator broadcasts the same requested video channel to all admitted devices, but each Radio chooses its own hardware centre, gain and supported sample rate. Do not force identical gain or assume identical RF response. Keep each adapter's receiver generation, bank sequence, stream epoch and decoder counters private to that instance.

### Per-adapter lifecycle

```mermaid
stateDiagram-v2
    [*] --> Discovered
    Discovered --> Opening
    Opening --> Idle: open successful
    Opening --> Failed: open / permission / claim error
    Idle --> Acquiring: watch requested
    Acquiring --> Streaming: decoder sync acquired
    Acquiring --> Degraded: timeout / queue pressure
    Streaming --> Degraded: drops / holdover / overload
    Degraded --> Streaming: stable recovery
    Degraded --> Restarting: stream restart / receiver fault
    Restarting --> Acquiring: device stream restored
    Restarting --> Failed: retry exhausted / unplugged
    Streaming --> Idle: stop watch
    Idle --> Removed: hot unplug
    Failed --> Opening: retry / permission restored
    Removed --> Discovered: re-enumerated
```

Keep these state machines independent. A secondary adapter's unplug, USB stall, queue overflow or decoder reacquisition must not reset a healthy adapter.

### Start, stop and failure isolation

- Start devices sequentially, not simultaneously, to avoid a synchronised USB bring-up and CPU burst.
- Each device has its own receiver callback and bank queue. The callback remains copy-only.
- Each device's DSP and decoder threads remain independent. A shared fusion worker consumes completed-line records after the decoder boundary.
- On a secondary failure, remove only that source from fusion and continue with the best valid remaining source. If only one source remains, use its existing output path. If none remain, show the existing no-signal/failure state.
- Re-enumeration must not silently bind a new physical adapter to the failed adapter's identity. Require a stable USB port path or explicit user reassignment.
- On shutdown, stop receiver workers first, then join per-device DSP/decode workers, then release device handles and line-ring storage. Do not destroy a callback target while its receiver thread can still call it.

### Android versus Linux

**Android**
- Android's USB permission flow supplies a file descriptor for a particular device; pass that fd to its Radio instance.
- A granted fd is not a durable device identity and must not be reused after detach.
- In the pinned wifi-sdr source, automatic in-place full re-open after repeated stream faults is conditional on `sys_fd < 0`; an Android fd-backed receiver cannot use that same re-open path (`src/receiver.cpp:459-472`). The Android coordinator must request/reacquire permission and reopen the device after a terminal fault.
- Keep the current single-adapter Android path unchanged until the multi-device permission and UI flow is separately tested.

**Linux / Raspberry Pi**
- Use bus + port path selection through wifi-sdr's existing `Receiver::open()` selector.
- Record USB topology and map each adapter to its xHCI/root-hub path. Two adapters on different ports may still share one upstream controller or hub bandwidth.
- Device discovery, stable identity and controller-level bandwidth admission are host responsibilities; they do not belong inside the video decoder.

## 4. Resource and latency constraints

### USB transfer memory

The pinned wifi-sdr header documents bulk-IN transfers of about 16 kB each, a maximum depth of 1024, and that all adapters share the kernel usbfs memory limit (16 MiB by default) (`third_party/wifi-sdr/src/receiver.h:52-56`).

The current Radio chooses a depth of 768 for a 40 MS/s USB 3 watch (`native/radio/radio.cpp:32-49, 233-250`). At approximately 16 kB per transfer, that is approximately 12 MiB of posted transfer memory per adapter:

| Active 40 MS/s adapters | Approx. posted transfer memory |
|---:|---:|
| 1 | 12 MiB |
| 2 | 24 MiB |
| 4 | 48 MiB |

These are arithmetic estimates from the documented transfer size and configured depth, not measured allocations. Two or four 40 MS/s adapters cannot be assumed to fit under the documented 16 MiB default usbfs limit. The limit, URB depth and actual allocation must be checked on the target Linux image. Do not silently multiply 768 transfers per device.

### Stream bandwidth

The current unpacker treats each bank sample as an 8-byte packed word (`native/radio/radio.cpp:321-334`). If that is the sustained on-wire payload for the chosen adapter and mode, the payload-rate estimate is:

| Per-device sample rate | 8-byte packed payload |
|---:|---:|
| 20 MS/s | 160 MB/s |
| 40 MS/s | 320 MB/s |

Multiply by the number of active adapters before USB protocol overhead. This is a conservative planning estimate from the current unpack representation, not a measured sustained USB throughput figure; confirm the actual bank format and bus traffic on hardware. Four receivers at 40 MS/s must be treated as a high-risk configuration until measured on the exact Pi 5 port/controller topology.

### Queueing and added latency

The existing 512-bank queue can represent roughly 100 ms of backlog at 40 MS/s; the decode queue can represent roughly 26 ms. Those are per-Radio limits, not a shared global pool. Multiplying the number of Radio instances multiplies the potential backlog and memory use. Fusion must add a separately bounded completed-line ring, not an unbounded queue.

Instrument per adapter:
- bank sequence gaps, generation changes, receiver restarts and mid-transfer drops;
- bank queue occupancy and dropped banks;
- decode queue occupancy and dropped blocks;
- DSP/decode CPU load and per-line callback time;
- capture timestamp age, completed-line arrival skew and fusion queue age;
- source eligibility / fallback transitions.

Report acquisition-to-decoded-line and decoded-line-to-fusion delays separately. Do not claim a multi-receiver latency budget until it has been measured.

### Thread count

One current Radio starts a receiver stream worker plus DSP and decode threads. N Radio instances therefore imply approximately 3N worker threads before the fusion/UI threads. Thread placement and CPU saturation must be measured on Pi 5; do not assume the single-Radio affinity policy scales linearly.

## 5. Control-plane rules

- All devices receive the same requested RF channel and analog/NTSC-PAL policy, but tune, centre, gain and supported sample rate are negotiated per device.
- Each Radio owns its own fallback policy. A 40-to-20 MS/s fallback on one adapter must not retune or restart the others.
- Keep per-device `Mode`, `mode_epoch`, `BankMeta.gen` and `BankMeta.seq` local. Coordinator commands should be idempotent and tagged with a coordinator configuration generation to prevent stale asynchronous status from overwriting newer user intent.
- The coordinator should define one primary source for whole-line fallback, but source choice must be independent from USB identity and must not alter decoder sync.
- A hot-unplug event removes that device's pending fusion lines and invalidates its registration model; it does not clear other devices' queues.
- Do not centralise IQ combination across independent adapters. Fusion begins after each decoder has produced final RGBX rows.

## 6. Implementation milestones

1. **M0 — single-instance invariance:** tests proving the existing `Radio` path behaves identically with no coordinator.
2. **M1 — device locator:** add explicit Linux bus/port selection while retaining the Android fd overload. Test opening two distinct adapters by stable identity.
3. **M2 — isolated worker manager:** create/destroy two Radio instances; verify independent queues, status, tuning, restart and unplug behaviour.
4. **M3 — one-channel multi-decode:** tune two adapters to the same channel and collect per-device completed-line streams. No pixel fusion yet.
5. **M4 — admission and degradation:** measure USB bandwidth, usbfs memory, CPU and queue pressure; support per-device 20/40 MS/s selection and disable overloaded secondary sources.
6. **M5 — fusion integration:** connect the FUS-001 line callback and FUS-002 registration only after their contracts are reviewed; retain whole-source fallback.
7. **M6 — 4-device experiment:** attempt four adapters only after two-device sustained operation passes with margin.

## TESTS

- Source audit only; no build, unit tests, Pi 5 test or multi-adapter hardware test was run.
- Required:
  - open two distinct devices by bus/port and verify each stream's VID/PID + physical path identity;
  - run two devices at the same frequency and verify independent `gen`, `seq`, queues and decoder statistics;
  - unplug/replug one device while the other remains live;
  - force a receiver restart and queue overflow on one device; verify no effect on the other;
  - verify Android fd detach/re-permission/reopen separately;
  - measure sustained USB throughput, usbfs allocations, CPU load, queue occupancy and latency for 1/2/4 devices;
  - verify a secondary failure leaves a correct single-source fallback.

## CONCERNS

- Current `Radio::open(int fd)` lacks desktop bus/port selection; the lower-level pinned receiver already supports it.
- Existing 40 MS/s watch URB depth appears incompatible with the documented default usbfs memory limit when multiplied to 2/4 devices.
- The packed-bank payload estimate implies severe shared-controller bandwidth pressure at 2/4 devices; it must be validated against actual USB traffic and the Pi 5 topology.
- Android fd-backed receivers cannot use wifi-sdr's same in-place full-reopen fallback; Android permission recovery is required.
- The current Radio's per-device fallback/status logic is not yet a multi-device manager.
- No numerical CPU budget or sustainable 2/4-device rate is claimed.

## HANDOFF

Reviewer: independently check the pinned wifi-sdr selector and Android fd recovery behaviour, validate transfer-memory and payload calculations, and review whether a collection of isolated `Radio` instances is the safest first architecture. Coordinate with HW-001 (#2), UP-002 (#6) and HOST-001 (#21) for measured USB/host constraints. Do not implement four-device support before the two-device sustained experiment passes.


## REVIEW CORRECTIONS — RESOURCE ACCOUNTING AND QUEUE LATENCY (2026-12-09)

This addendum incorporates the independent review of PR #26. It clarifies accounting semantics; it does not turn estimates into measured results.

### Transfer-memory accounting

The 16 KiB × 768 calculation is **posted USB transfer-buffer memory per adapter** (approximately 12 MiB under the stated assumptions). It is not the adapter's total memory footprint. It excludes libusb/kernel bookkeeping and transfer descriptors, receiver-bank queues and reusable bank-pool storage, unpacked IQ working vectors and DSP scratch buffers, decode queues, line/frame buffers and future completed-line rings, plus allocator and thread-stack overhead.

Consequently, do not use the 12 MiB figure as a total-RAM estimate. The documented 16 MiB usbfs limit is a separate host-side constraint on USB transfer allocations, not a complete process-memory budget. Validate actual usbfs allocation and process RSS independently on the target Linux image.

### Packed bank word versus RF paths

The current unpacker consumes an 8-byte packed bank word for each complex sample slot. This is the adapter's packed bank representation, not 8 bytes per antenna path. For a dual-path device, do not multiply the table's payload rate by two unless a different bank format is measured and confirmed. Keep this distinction adjacent to the rate table in any future resource report.

The 20/40 MS/s figures remain payload arithmetic from the packed representation (160/320 MB/s per adapter before protocol overhead), not measured sustained USB throughput. Hardware captures and bus counters are required before setting an admission limit.

### Receiver-bank queue payload capacity

The HOST-001 source audit (PR #32) confirms the current bank queue's payload bound: each queued `on_bank()` entry owns a copied 64-KiB bank vector, and `Radio::_qcap` is 512. At full queue occupancy this is **32 MiB of bank payload per Radio**. The linear capacity totals are:

| Radio instances | Maximum queued bank payload |
|---:|---:|
| 1 | 32 MiB |
| 2 | 64 MiB |
| 4 | 128 MiB |

These figures are payload capacity, not a prediction of steady-state resident memory: actual occupancy depends on load, and vector/object/allocator overhead is additional. The `_pool` recycles bank vectors; do not automatically add another 32 MiB per Radio as a second pool allocation unless simultaneous ownership is demonstrated by the implementation. This accounting is separate from the posted USB transfer buffers above, decode queue/buffers, unpacked IQ/DSP working storage, frame/line buffers, and fusion slots. The 12-MiB URB estimate must not be presented as a total per-adapter memory budget.

On a 2-GiB Pi 5, admission and degradation policy must consider this queue payload bound alongside measured process RSS and actual queue occupancy. Instrument queue occupancy/high-water mark and oldest-item residence time; do not rely on queue duration alone.

### Queue duration is capacity, not steady-state latency

The approximately 100 ms bank-queue and 26 ms decode-queue figures describe the maximum representable backlog under the report's stated sample-rate assumptions. They are not measured or expected steady-state latency. A queue can remain nearly empty during normal operation or accumulate substantial age under overload.

Instrumentation must report instantaneous and high-water queue occupancy, oldest-item age / enqueue-to-dequeue residence time, drop count and gap propagation, and source timestamp age separately from callback/processing delay. Do not add queue capacities and present the sum as normal pipeline latency. Report measured queue-age distributions under sustained one- and two-adapter load.

### Admission gate remains unchanged

A sustained two-adapter test is the admission gate before attempting four adapters. It must record USB topology (including whether adapters share a hub/controller), actual bus throughput, usbfs transfer allocation, process RSS, CPU utilisation, queue occupancy/age and sample/block drops. The architecture remains conditional until this experiment passes with measured headroom.
