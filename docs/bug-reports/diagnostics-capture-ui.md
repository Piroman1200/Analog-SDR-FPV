## Bug report / implementation scope

**Observed behaviour**
- The diagnostic capture buttons were visually mis-sized/misaligned ("wonky"), with inconsistent-looking button layout and touch targets.
- The `24 MiB` label could wrap or clip at supported screen widths/densities.

**Expected behaviour**
- The `5 s` and `24 MiB` actions have consistent height, padding, baseline alignment and adequate touch targets.
- Neither label wraps or clips; controls remain balanced on narrow tablet/phone widths.
- Explanatory copy remains readable and does not force the action row into an unstable layout.

**Implementation**
- `MenuView.kt`: the action group has a stable 192 dp width; both actions use equal weighted widths, matching 44 dp heights, centered single-line labels and an 80 dp minimum width.
- Labels use a compact fixed 11 sp size, reduced horizontal padding and a wider 192 dp group so `24 MiB` remains complete at large font scales.
- Capture callbacks and capture modes are unchanged.
- The diagnostic description is shortened without changing the meaning of either capture mode.

**Acceptance criteria**
1. [x] Both labels are configured as single-line text with deterministic 11 sp sizing; neither ellipsizes.
2. [x] Buttons have matching sizing, padding and touch-target height.
3. [x] The capture group reserves 192 dp; both labels fit at 2.0x font scale without ellipsizing.
4. [x] Robolectric regression test checks both complete labels, equal button heights, 44 dp touch targets and unchanged callbacks at 2.0x font scale in a 732 dp landscape layout.
5. [ ] Verify no clipping, overlap or layout shift in portrait/landscape on physical supported devices.

**Status**
Implementation and regression coverage are committed in PR #232. The text size is fixed at 11 sp (and therefore still follows the system font scale); it is not auto-sized. The Robolectric test covers a 732 dp landscape profile, not a physical phone. Physical-device layout verification remains pending.
