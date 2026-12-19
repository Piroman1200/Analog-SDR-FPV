## Bug report / implementation scope

**Observed behaviour**
- The diagnostic capture buttons are visually mis-sized/misaligned ("wonky"), with inconsistent-looking button layout and touch targets.
- The `24 MiB` label must remain on one line and be legible at supported screen widths/densities.

**Expected behaviour**
- The `5 s` and `24 MiB` actions have consistent height, padding, baseline alignment and adequate touch targets.
- Neither label wraps or clips; controls remain balanced on narrow tablet/phone widths.
- Explanatory copy remains readable and does not force the action row into an unstable layout.

**Investigation starting points**
- `android/app/src/main/java/com/fpvdroid/app/MenuView.kt`, diagnostic capture row around the `5 s` / `24 MiB` buttons.
- Shared `PillButton`, `SettingRow` and sizing helpers.

**Acceptance criteria**
1. Both labels render on one line at supported densities and widths.
2. Buttons align and have consistent hit areas.
3. No clipping, overlap or layout shift in portrait/landscape.
4. Add or update UI/layout tests where available; record manual device checks separately.

**Status**
Draft tracking PR only. No implementation is included yet; this PR records the defect and acceptance criteria for a focused implementation.