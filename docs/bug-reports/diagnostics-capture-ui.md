## Bug report / implementation scope

**Observed behaviour**
- The diagnostic capture buttons were visually mis-sized/misaligned ("wonky"), with inconsistent-looking button layout and touch targets.
- The `24 MiB` label could wrap or clip at supported screen widths/densities.

**Expected behaviour**
- The `5 s` and `24 MiB` actions have consistent height, padding, baseline alignment and adequate touch targets.
- Neither label wraps or clips; controls remain balanced on narrow tablet/phone widths.
- Explanatory copy remains readable and does not force the action row into an unstable layout.

**Implementation**
- `MenuView.kt`: both actions use equal weighted widths, matching 44 dp heights, centered single-line labels, matching padding and an 80 dp minimum width.
- Capture callbacks and capture modes are unchanged.
- The diagnostic description is shortened without changing the meaning of either capture mode.

**Acceptance criteria**
1. [x] Both labels are configured as single-line text.
2. [x] Buttons have matching sizing, padding and touch-target height.
3. [ ] Verify no clipping, overlap or layout shift in portrait/landscape on supported devices.
4. [ ] Add or update UI/layout tests where available; record manual device checks separately.

**Status**
Implementation is committed in PR #232. Automated checks on the final head and physical-device layout verification remain pending.
