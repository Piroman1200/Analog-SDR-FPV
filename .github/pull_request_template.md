## Scope and acceptance

- [ ] Read `AGENTS.md` and `agents/README.md`.
- [ ] State the task/issue and finite feature checklist.
- [ ] Identify the exact base branch/SHA and source PR heads (for integration work).
- [ ] Implement all agreed features end-to-end, including failure, restart and lifecycle paths.
- [ ] Preserve legacy single-receiver behaviour unless this PR explicitly changes it.
- [ ] Add regression tests for changed behaviour and failure cases.
- [ ] Update user/developer documentation and third-party notices where required.

## Validation

- [ ] Native build and CTest (exact final head).
- [ ] ASan/UBSan (where native code changes).
- [ ] PAL/NTSC replay (where decoder or pipeline behaviour changes).
- [ ] Android unit/scenario tests and APK build (where Android/JNI changes).
- [ ] Performance comparison includes fixture, host/device, build mode, run duration and repeated-run statistics.
- [ ] Physical hardware tests are explicitly marked PASS / FAIL / NOT RUN; CI is not hardware acceptance.

## Results

**TASK ID:**

**STATUS:** COMPLETE / PARTIAL / BLOCKED

**Base SHA:**

**Head SHA:**

**Implemented checklist:**

**Validation commands and exact-head results:**

**Failures investigated and fixes:**

**External blockers:**

**Hardware-only acceptance still required:**

**Known risks / assumptions:**
