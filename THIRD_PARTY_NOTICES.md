# Third-party notices

The fpvDROID application and project source code is licensed under GNU GPL version 2 only
(`GPL-2.0-only`; see [LICENSE](LICENSE)). The entries below identify incorporated projects,
submodules and assets. Each component retains its stated license; this file does not relicense
independent third-party components.

## GPL-2.0 source and adaptations

- **kepyur** — the application baseline and inherited native DSP/radio code. The fork-base commit
  `eb0169fdcf73aea1a1363a5a7cc9d9e962942c8c` in
  [gilankpam/kepyur](https://github.com/gilankpam/kepyur) already had the README declaration
  `License: GPL-2.0`. The upstream maintainer later added the full GPLv2 license text in commit
  `2cef29216dfdeafba510336e1cdebe052e5902cc`.
- **Play RX** — GPL-2.0 code adapted into the decoder and radio. The importing commits
  `da6c4f34bc2bffa8dfee1501ce58ba74814b9f22` (picture processing) and
  `79d7afa56891b7297b2fef47342b3778f1c60a75` (diversity, tuning and stream patches) explicitly
  identify [scerstt/PlayRX](https://github.com/scerstt/PlayRX) and its GPL-2.0 license. The upstream
  repository contains a GPL version 2 `LICENSE`.
- **FPVDesktopWiFiReceiver** — `native/dsp/digital.cpp` is documented in importing commit
  `658301e60622472e9eba9019b43535d384aaa121` as ported from
  `src/kp_ext/digital_scan.cpp` in
  [Pwn3dP4nd4/fpvdesktopwifireceiver](https://github.com/Pwn3dP4nd4/fpvdesktopwifireceiver),
  identified there as GPL-2.0. Preserve this attribution when modifying the detector.
- **wifi-sdr** — submodule `third_party/wifi-sdr`, pinned at
  `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`. Its README explicitly licenses `src/` and
  `tools/` under GPL-2.0-only. Its nested `external/devourer` submodule is pinned at
  `f46c28a7d254edbb08a32cf63073c0cde2224964`.
- **devourer** — the nested submodule above, from
  [snokvist/devourer](https://github.com/snokvist/devourer), licensed GPL-2.0.

## Other third-party components

- **libusb** — submodule `third_party/libusb`, pinned at
  `15a7ebb4d426c5ce196684347d2b7cafad862626`, under GNU LGPL version 2.1. The upstream
  `COPYING` file is retained in the submodule.
- **HDZero OSD font** — `android/app/src/main/assets/osd/BTFL_000.bmp`, the Betaflight OSD font
  from [hdzero-goggle](https://github.com/hd-zero/hdzero-goggle)
  (`mkapp/app/resource/OSD/FC/BTFL_000.bmp`), unmodified, by way of
  [kepyur](https://github.com/gilankpam/kepyur).

```
MIT License

Copyright (c) 2022 The HDZero Goggle Project

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```


## coi-serviceworker

`web/site/coi-serviceworker.js`, from [coi-serviceworker](https://github.com/gzuidhof/coi-serviceworker), is distributed under the MIT License. Its license text is also retained at `web/site/coi-serviceworker.LICENSE`.

```
MIT License

Copyright (c) 2021 Guido Zuidhof

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
