# TASK HW-001 — RTL8812BU adapter and USB acquisition feasibility

- **STATUS:** COMPLETE (research and feasibility report; no code or hardware changes)
- **OWNER:** ChatGPT Reviewer
- **DATE:** 2026-12-09
- **SCOPE:** COMFAST CF-924AC V2, LB-LINK BL-M8812EU family, acquisition path, operating systems, and prior baseband-decoder ideas.

## Executive conclusion

| Candidate | Finding | Reason |
|---|---|---|
| COMFAST CF-924AC V2 | **CONDITIONAL GO** for the current RTL8812BU architecture; not yet purchase-verified | Manufacturer documentation identifies RTL8812BU and USB 3.0, matching the required chipset/interface. The exact model's USB VID:PID, PCB revision and RF FEM part number are not established by the public primary documents found. It must enumerate as `0bda:b812` or be given a verified alias before the current app will accept it. |
| LB-LINK BL-M8812EU (exact suffix not supplied) | **NO-GO** for the current fpvDROID app | The identifiable manufacturer product is BL-M8812EU2: RTL8812EU-CG over USB 2.0. wifi-sdr can use RTL8812EU at 5 MS/s continuous or up to 40 MS/s gapped, but fpvDROID opens only RTL8812BU and requires a SuperSpeed link for live video. The exact model suffix must be confirmed. |
| ADV7180 / TVP5150 | **NO-GO** as RF acquisition devices | They are composite/S-video/component baseband video decoders. They do not receive or demodulate 5.8 GHz RF and do not produce the raw-IQ stream this application uses. |
| Generic DVR modules | **NOT EVALUABLE / NOT A SUBSTITUTE** | No exact module is specified. A conventional DVR accepts already-demodulated baseband video; it is not an RTL8812BU-style raw-IQ receiver. |

No purchasing recommendation is made. For CF-924AC V2, obtain a sample or a seller-supplied USB descriptor dump first; do not infer its VID:PID from the chipset alone.

## 1. Candidate hardware evidence

### COMFAST CF-924AC V2

**Verified from manufacturer/FCC material**
- COMFAST's [CF-924AC V2 specification sheet](https://www.encomfast.com/wp-content/uploads/2025/11/CF-924AC-V2.pdf) identifies the chipset as **Realtek RTL8812BU**, the host interface as **USB 3.0**, dual-band operation at 2.4 GHz and 5.18–5.825 GHz, and two external antennas.
- COMFAST's [official product page](https://www.encomfast.com/uk/product/1300mbps-usb-wireless-adapter-7/) identifies the product as **CF-924AC V2** and repeats the USB 3.0 / dual-band specifications.
- The vendor's [official driver-download page](https://www.comfast.cn/index.php?a=show&c=content&catid=30&id=431&m=content) groups CF-924AC and CF-924AC V2 driver packages. These are ordinary WLAN driver packages; their existence does not establish raw-IQ support.
- FCC filing identity is **OYRCF-924AC**, with the product label identifying **CF-924AC V2**. The public filing material does not establish a PCB revision or disclose the RF FEM part number.

**Not verified**
- No manufacturer datasheet or public descriptor record found for this exact model states its USB VID:PID.
- The exact PCB revision and external PA/LNA/FEM component numbers are not published in the material reviewed. The model suffix “V2” is a product/model designation, not a verified PCB revision.
- The repository README links a generic COMFAST RTL8812BU USB 3.0 adapter and says the tested unit reports `0bda:b812`; the linked listing does not identify that unit unambiguously as CF-924AC V2. Do not treat this as proof of this exact model's VID:PID.

**Compatibility condition**
- The current app accepts Realtek `0bda:b812` and three explicit TP-Link aliases only: `2357:0115`, `2357:012d`, `2357:0138`.
- The wifi-sdr library's default 8812BU ID is `0bda:b812`; its alias table contains those TP-Link products, not a COMFAST-specific VID:PID.
- Therefore CF-924AC V2 is a chipset/interface match, but it is only a software-compatible candidate if the actual unit enumerates as `0bda:b812`. If it reports another VID:PID, an explicit, evidence-backed alias and Android USB filter entry would be needed. That would be a later code task, not part of this research-only order.

### LB-LINK BL-M8812EU family

The issue names “BL-M8812EU” without a suffix. The LB-LINK primary product page I could verify is [BL-M8812EU2](https://www.lb-link.com/pl/M8812EU2-2T2R-802-11a-n-ac-WiFi-Module-pd548696668.html).

**Verified for BL-M8812EU2**
- Chipset: **RTL8812EU-CG**.
- Host interface: **USB 2.0**.
- RF: single-band 5 GHz, 2T2R, external IPEX antenna connectors, built-in high-power FEM.
- Supply: 5 V; manufacturer lists up to 1.8 A maximum.
- Dimensions: 32 × 32 × 3.4 mm.
- The published product page does not identify the FEM IC part numbers or a PCB revision.

**Driver/library support is not the same as app support**
- The pinned wifi-sdr README lists RTL8812EU as `0bda:a81a`, USB 2 only: **2.5 and 5 MS/s continuous**, up to **40 MS/s gapped**. It notes that this board family has no 2.4 GHz front end.
- The source maps `0bda:a81a` to the RTL8812EU/Jaguar3 path, but the exact BL-M8812EU2 module's VID:PID was not independently confirmed from the LB-LINK product sheet.
- The current fpvDROID app does not open that path: `Radio::open()` requests `wsdr::kPid8812bu`; Android's device filter and `UsbLink.ours()` accept `0bda:b812` and the TP-Link 8812BU aliases, not `0bda:a81a`.
- The USB 3 mode-switch code is explicitly 8812BU-only. The app marks a link that remains USB 2 as `USB2`, not `RUNNING`. The current video path expects the 40 MS/s continuous 8812BU stream; gapped 40 MS/s is for spectrum/FFT, not continuous video.

**Conclusion:** if the intended part is BL-M8812EU2, it is not a drop-in replacement for the current fpvDROID receiver. It may be usable in a separately adapted lower-rate or spectrum-only tool, but that is outside this app's present acquisition path. If “BL-M8812EU” means another suffix/revision, its exact label and datasheet are needed before extending this conclusion.

## 2. Current acquisition path and signal chain

The pinned [wifi-sdr README](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/README.md) describes the chip's logic-analyser tap: it samples 12-bit ADC data into an on-chip ring; a small program on the chip's embedded CPU ships 64 KiB banks to the host over USB bulk-IN/C2H. On the host, wifi-sdr reassembles and checks the banks before exposing an SDR stream.

```mermaid
flowchart LR
  A["5.8 GHz analog FPV RF"] --> B["Antenna(s) and RF front end"]
  B --> C["RTL8812BU RF/baseband and ADC"]
  C --> D["On-chip logic-analyser tap\n12-bit I/Q samples"]
  D --> E["On-chip MIPS streamer\n64 KiB ring banks"]
  E --> F["USB bulk-IN / C2H\nSuperSpeed for 40 MS/s continuous"]
  F --> G["libusb + devourer\nchip bring-up and USB access"]
  G --> H["wifi-sdr Session / Receiver\nbank checks and BankMeta"]
  H --> I["fpvDROID bank callback\ncopy into bounded queue"]
  I --> J["Unpack signed 12-bit I/Q\nDC repair / frequency shift"]
  J --> K["Optional path-A/B diversity"]
  K --> L["Software FM demodulation"]
  L --> M["Video sync, luma/chroma and colour decode"]
  M --> N["Frames to Android renderer"]
```

Code trace:
1. Android's `UsbLink.kt` obtains permission, opens `UsbDeviceConnection`, gets its file descriptor, attempts the RTL8812BU USB 2→3 switch, and passes the descriptor to JNI.
2. JNI calls `wsdr::request_usb3_fd(fd)` and `Radio::open(fd)`. The USB switch function rejects PIDs other than `kPid8812bu`.
3. `Radio::open()` calls `Receiver::open(wsdr::kPid8812bu, ... fd)`, configures 40 MS/s, and starts the receiver.
4. wifi-sdr's `Session::open()` uses libusb and devourer to claim and initialise the adapter; Android uses `libusb_wrap_sys_device` on the granted fd rather than enumerating the USB bus.
5. The receiver's stream callback hands each bank to `Radio::on_bank()`, which only copies it into a queue. `Radio::unpack()` converts the packed LA words to signed I/Q using `la_i()` / `la_q()`; the watch path repairs DC, optionally combines antenna paths, and calls the software front end's demodulator and video decoder.

This is a direct RF-to-IQ-to-software-video architecture. There is no CVBS output stage between the Wi-Fi adapter and the decoder.

## 3. Operating-system support

| OS | Evidence in this project/upstream | Assessment |
|---|---|---|
| Linux | wifi-sdr uses libusb/devourer; `tools/70-wsdr.rules` grants USB access for supported IDs; the README documents the udev setup and rtw88 guard. The native CMake build includes desktop receiver tools. | **Supported for the 8812BU raw-IQ toolchain**, subject to the exact VID:PID, permissions, kernel-driver claim and host-controller behaviour. wifi-sdr labels itself experimental. |
| Android | The current app uses Android USB Host permission, `UsbDeviceConnection` file descriptors, `libusb_wrap_sys_device`, a USB 3 re-enumeration path and a USB2 status. The Android filter is restricted to the listed 8812BU IDs. | **Supported for the listed RTL8812BU IDs**. USB 3 is required for the intended live-video stream. USB2 fallback is reported as `USB2`, not a working video state. The 8812EU candidate is not accepted. |
| Windows | Play RX is a Windows receiver based on the same family of code. Its setup instructions require WinUSB (normally installed with Zadig) and its 40 MS/s build uses a libusb WinUSB RAW_IO patch. This fork carries selected Play RX wifi-sdr/devourer patches, but does not carry Play RX's libusb RAW_IO patch or a Windows packaging/test workflow. | **Not established as supported by this fpvDROID fork.** The upstream Windows work is evidence that a related receiver can run on Windows; it is not evidence that this fork's 40 MS/s desktop path is complete or validated. |

USB 3 is not guaranteed solely by the adapter's connector: the host, OTG cable/hub and xHCI controller matter. The pinned wifi-sdr README records host-controller-specific USB3/C2H wedging and recommends testing the actual host. The application includes stream recovery, but that does not make every USB3 host equivalent.

## 4. Prior ADV7180 / TVP5150 / DVR ideas

- Analog Devices describes [ADV7180](https://www.analog.com/en/products/adv7180.html) as a 10-bit SDTV decoder accepting CVBS, S-Video and component baseband video and outputting BT.656 digital video.
- Texas Instruments describes [TVP5150](https://www.ti.com/product/TVP5150) as a baseband NTSC/PAL decoder accepting composite/S-Video and outputting YUV 4:2:2 / BT.656.
- Neither device is a 5.8 GHz RF tuner, downconverter or raw-IQ ADC path. Either could be used downstream of a separate analog RF receiver/demodulator that already outputs composite video, but that would be a different architecture from the current RTL8812BU/wifi-sdr design.
- “DVR module” is not a sufficient part description. A conventional CVBS DVR/capture board also expects already-demodulated baseband video; it does not replace the 5.8 GHz RF receiver. No DVR candidate can be assessed without a specific module, interface and datasheet.

## 5. Unknowns / required evidence before hardware selection

For CF-924AC V2, request or measure:
1. Exact USB descriptor dump from the offered V2 unit (`VID:PID`, bcdDevice, interface and endpoint descriptors). Required current-app match: `0bda:b812`.
2. Clear PCB photographs and any board revision marking; identify the FEM/PA/LNA part numbers if visible.
3. Confirm it enumerates at SuperSpeed on the target Android phone/OTG path and remains stable under a sustained 40 MS/s stream.
4. Confirm the offered unit is **V2**, not CF-924AC, V3 or a relabelled RTL8822CU/other variant.

For the LB-LINK module:
1. Confirm exact suffix (EU2, EU6-6W, or other) and board revision.
2. Obtain its actual USB descriptors and confirm whether it enumerates as `0bda:a81a`.
3. Confirm power draw and external 5 V supply requirements on the intended host.

## 6. Sources and implementation references

**Primary product/vendor references**
- [COMFAST CF-924AC V2 datasheet](https://www.encomfast.com/wp-content/uploads/2025/11/CF-924AC-V2.pdf)
- [COMFAST CF-924AC V2 product page](https://www.encomfast.com/uk/product/1300mbps-usb-wireless-adapter-7/)
- [COMFAST official driver page](https://www.comfast.cn/index.php?a=show&c=content&catid=30&id=431&m=content)
- [LB-LINK BL-M8812EU2 product page](https://www.lb-link.com/pl/M8812EU2-2T2R-802-11a-n-ac-WiFi-Module-pd548696668.html)
- [Analog Devices ADV7180](https://www.analog.com/en/products/adv7180.html)
- [Texas Instruments TVP5150](https://www.ti.com/product/TVP5150)

**Pinned implementation sources**
- [wifi-sdr README at pinned commit](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/README.md)
- [wifi-sdr session.h at pinned commit](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/src/session.h)
- [wifi-sdr receiver.cpp at pinned commit](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/src/receiver.cpp) and [USB mode switch](https://github.com/gilankpam/wifi-sdr/blob/6b70d2275b29afbd179b0bceaecba2c1c16db2b4/src/usbmode.cpp)
- [fpvDROID USB device filter](../../../android/app/src/main/res/xml/device_filter.xml)
- [fpvDROID UsbLink](../../../android/app/src/main/java/com/fpvdroid/app/UsbLink.kt)
- [fpvDROID native radio](../../../native/radio/radio.cpp)
- [fpvDROID native CMake / radio target](../../../native/CMakeLists.txt)
- [Play RX Windows instructions and WinUSB requirements](https://github.com/scerstt/PlayRX/blob/8e7a3c02c07c98e503843f12e517a6e59a6df56c/README.md)

## Handoff

- Branch: `reviewer/hw-001`
- Deliverable: `agents/chatgpt-reviewer/results/001-hardware-feasibility.md`
- Research only. No code, BOM, adapter firmware or submodule pin changed.
- No physical adapter was available for USB enumeration, RF-front-end inspection or sustained-stream testing. 
