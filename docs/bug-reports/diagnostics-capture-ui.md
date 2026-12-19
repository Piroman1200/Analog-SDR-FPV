## Bug report / implementation scope

**Observed behaviour**
- The diagnostic capture buttons were visually mis-sized/misaligned ("wonky"), with inconsistent-looking button layout and touch targets.
- The `24 MiB` label could wrap or clip at supported screen widths/densities.

**Expected behaviour**
- The `5 s` and `24 MiB` actions have consistent height, padding, baseline alignment and adequate touch targets.
- Neither label wraps or clips; controls remain balanced on narrow tablet/phone widths.
- Explanatory copy remains readable and does not force the action row into an unstable layout.

**Implementation**
- `MenuView.kt`: the capture section is a vertical panel; its action group fills the available card width and switches between a horizontal pair and a vertical stack at a 220 dp width threshold.
- Both actions retain matching 44 dp touch targets, centered single-line labels and unchanged capture callbacks. Buttons no longer impose a minimum width that can force the group outside a compact card.
- Labels use a compact fixed 11 sp size and reduced horizontal padding so `24 MiB` remains complete at large font scales within the supported compact layout.
- Capture callbacks and capture modes are unchanged.
- The diagnostic description is shortened without changing the meaning of either capture mode.

**Acceptance criteria**
1. [x] Both labels are configured as single-line text with deterministic 11 sp sizing; neither ellipsizes.
2. [x] Buttons have matching sizing, padding and touch-target height.
3. [x] The action group switches to a vertical stack below 220 dp and fills the available card width; both labels fit at 2.0x font scale without ellipsizing.
4. [x] Robolectric regression test checks both complete labels, equal button heights, 44 dp touch targets and unchanged callbacks at 2.0x font scale in a 732 dp landscape layout.
5. [x] Robolectric compact-portrait regression checks that the actions stack, remain inside the clipped card and retain complete labels at 2.0x font scale.
6. [ ] Verify no clipping, overlap or layout shift in portrait/landscape on physical supported devices.

**Status**
Implementation and regression coverage are committed in PR #232. The text size is fixed at 11 sp (and therefore still follows the system font scale); it is not auto-sized. The Robolectric tests cover a 732 dp landscape profile and a 360 dp compact portrait profile; neither substitutes for physical-device verification. Physical-device layout verification remains pending.
