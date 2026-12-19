## Bug report / implementation scope

**Observed behaviour**
- The top rows of the video image visibly move/wobble vertically.
- The symptom was reported in Off, Best, Combine and Fusion, so a Fusion-only workaround is not appropriate.
- Vsync changes the symptom; one reported configuration produced no visible video.

**Expected behaviour**
- Stable, evenly spaced raster rows and stable vertical position in every diversity mode.
- Partial-strip updates must not leave stale rows in the displayed texture.
- Vsync and non-Vsync presentation must preserve the same raster contents.

**Investigation**
- Inspected the shared Android presentation path in `native/render/screen.h`.
- `Screen::take_picture()` swaps the complete `_pending` and `_last` buffers when the accumulated dirty range covers the full raster. This leaves `_pending` one frame behind.
- The next `Screen::post()` receives the decoder's complete backing raster, even when the callback describes only a strip. The old code restored the full raster into `_pending` but marked only `f.y0..f.y1` dirty. Consequently, the GPU upload refreshed only that strip while other texture rows remained from the previous frame.
- This is a concrete shared renderer defect consistent with stale/moving bands. It is not proven to be the only cause of the reported on-device wobble.

**Implementation**
- `native/render/frame_damage.h`: shared `update_frame_buffer()` operation couples the rows copied with the rows marked dirty.
- `native/render/screen.h`: `Screen::post()` uses that operation. A restore after the buffer swap copies the complete raster and marks the complete raster dirty; ordinary strip callbacks retain narrow copy/damage ranges.
- `native/tests/screen_tests.cpp`: tests destination bytes and returned copy/damage ranges for full restoration and ordinary strip accumulation. The production post path and host regression test call the same helper.
- The test covers the production copy/damage decision, not EGL upload, row/field assembly, Vsync scheduling or physical display presentation.

**Exact-head software validation**
- Current PR head: `613d0eb0b5ad3c6f397c9f9272a9aa794e957589`.
- GitHub Actions `native-tests` run #1667: passed on this exact head.
- GitHub Actions `android` run #1606: passed on this exact head.
- The earlier expanded validation matrix (native CMake/CTest, ASan/UBSan, synthetic PAL/NTSC IQ replay, Android unit tests/debug APK, APK packaging, LGPL runtime substitution, Kestrel include-closure and reproducible source bundle) passed on `24fb2331fcde0a234f94dd7275a7863ea897a2a6`; do not attribute those results to the newer exact head unless rerun.

**Remaining device acceptance**
- Compare Off, Best, Combine and Fusion with Vsync enabled and disabled using identical receiver input.
- Verify row ordering, field boundaries, band presentation and vertical stability on the target device.
- Record whether the original top-row wobble is resolved. No physical-device result is claimed by the host tests.

**Status:** software implementation and exact-head native/Android CI are green; ready for independent review. Device symptom confirmation remains outstanding and should be tracked as post-merge hardware acceptance, not used to hold this software PR in draft.
