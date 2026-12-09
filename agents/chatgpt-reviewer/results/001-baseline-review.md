# TASK REV-001 — Baseline transfer review

STATUS: COMPLETE

## FINDINGS

### F-01 — Root application license is not authoritative in the repository (MEDIUM)

- `README.md:211` and `THIRD_PARTY_NOTICES.md:3` describe fpvDROID as GPL-2.0.
- The GitHub repository metadata reports no detected license, and the root tree contains no `LICENSE` file.
- `docs/upstream-provenance.md` correctly warns that the fpvDROID application’s legal licensing basis is not established by the fork relationship alone; it records kepyur’s inspected GPL-2.0-only license and an exact LICENSE blob SHA, while leaving inherited file mapping as follow-up work.
- This is not evidence that the GPL statement is wrong, but it is an unresolved provenance/distribution ambiguity. Have the project maintainer establish the intended root license and add/identify the authoritative license text and file-level provenance before relying on the README statement for redistribution.

### F-02 — CI does not validate pull requests or run the documented test suites (MEDIUM)

- `.github/workflows/android.yml` triggers only on pushes to `main` and manual dispatch; it has no `pull_request` trigger.
- Its sole job builds and signs a release APK, checks the signing certificate, and publishes rolling/draft releases. It does not invoke the documented JVM or native test suites.
- `docs/development.md` documents JVM tests (`cd android && gradle testDebugUnitTest`) and native tests (`ctest`; `scripts/build-desktop.sh` runs them).
- Consequently, PRs have no automated build/test gate from this workflow, and regressions in these existing suites are not automatically caught before merge. Add a PR-safe CI workflow that builds and runs the JVM/native tests without release-signing secrets or publishing artifacts. Keep release publication on protected `main` pushes.

### F-03 — Transfer PR merged without an independent review (PROCESS, MEDIUM)

- Transfer PR #1 was merged by its author, Piroman1200, at merge commit `681563366c4fe4948323a74a9aaa78cafdd1306f`.
- GitHub reports zero submitted reviews and zero inline review comments for PR #1.
- The newly added `AGENTS.md` requires at least one independent review before merging. The transfer PR therefore did not satisfy the repository’s stated review process. This is retrospective; the transfer is already merged. Apply the review gate to subsequent PRs.

### F-04 — Acceptance criteria are uneven across agent orders (LOW)

- The orders have clear scopes and concrete report deliverables.
- `agents/claude-1/orders/001-hardware-feasibility.md` and `agents/chatgpt-orchestrator/orders/001-integration-plan.md` state explicit conclusion/acceptance expectations.
- The video-path, upstream-audit, multi-receiver and replay/regression orders specify useful report contents but do not define comparable pass/fail or completeness checks.
- Before accepting those reports, the orchestrator should check that each required deliverable is present, evidence is cited, unknowns are explicit, and the requested decision/experiment or test matrix is actionable. A small acceptance checklist in each order would make handoffs more consistent.

## VERIFIED FACTS

- The transfer PR is [#1](https://github.com/Piroman1200/Analog-SDR-FPV/pull/1), titled “docs: transfer SDR-FPV project context and agent work queue”. It is merged.
- PR #1’s base was `565a8b6ad10153a449c812ff7667cf59475958c5`; its head was `f306337f423d53266647a9b3562f2de695c064f4`.
- GitHub’s compare API reports exactly 12 files added, with zero modified or deleted files. All 12 are Markdown project/agent documentation files.
- I independently compared the recursive trees of baseline commit `565a8b6ad10153a449c812ff7667cf59475958c5` and current `main` (`c2c5d0d060855c08531a22630836767050178534`). Across 245 paths covering `android/`, `native/`, `web/`, `third_party/`, `patches/`, `.gitmodules`, `README.md`, `THIRD_PARTY_NOTICES.md` and the Android workflow, there are zero changed paths.
- Both submodule gitlinks are unchanged: `third_party/libusb` = `15a7ebb4d426c5ce196684347d2b7cafad862626`; `third_party/wifi-sdr` = `6b70d2275b29afbd179b0bceaecba2c1c16db2b4`. `.gitmodules`, the existing README, third-party notices, patches and app source are unchanged.
- The merge commit retains both parents (the pre-transfer base and transfer head), so the prior history was not replaced.
- The new development plan appropriately labels the COMFAST/BL-M8812EU, ADV7180/TVP5150 and converter/DVR notes as research leads or unverified bench observations. It also explicitly warns against assuming independent RTL8812BU dongles are phase coherent.
- The provenance register is appropriately conservative about unresolved component licenses and instructs future agents to stop reuse where licensing is unclear.
- The dispatch board accurately labels the other work packages as prepared rather than started; no agent result reports exist in the current tree.

## IMPLEMENTATION

Read-only review only. No application, documentation, submodule or transfer-branch files were changed. This report is the only file added by this task.

## TESTS

- Compared GitHub PR #1 metadata, changed-file summary, merge parents, reviews and status checks.
- Compared recursive Git trees between the pre-transfer baseline and current `main`; no relevant paths changed.
- Inspected `AGENTS.md`, `CONTRIBUTING.md`, dispatch board, all current order files, project plan, provenance register, README, third-party notices, `.gitmodules`, Android workflow and development/build/test documentation.
- No build, JVM tests, native tests, or hardware tests were run. This was a documentation/history audit and the transfer diff contains no source changes. The absence of PR test automation is reported in F-02.

## CONCERNS

- F-01 should be resolved by the maintainer/licensing audit before redistribution claims are treated as definitive.
- F-02 is the most actionable engineering-process gap: the existing JVM/native tests are documented but are not run by the only workflow, and that workflow does not validate PRs.
- F-03 is a process nonconformance, not a defect in the transferred files.
- No accidental change to the inherited Android application or submodule metadata was found.

## HANDOFF

- Task: `REV-001`
- Reviewed repository: `Piroman1200/Analog-SDR-FPV`
- Baseline: `565a8b6ad10153a449c812ff7667cf59475958c5`
- Current main at review: `c2c5d0d060855c08531a22630836767050178534`
- Transfer merge: `681563366c4fe4948323a74a9aaa78cafdd1306f`
- Review branch: `agent/REV-001-baseline-review`
- Recommendation: transfer contents are intact; address the license-source ambiguity and add PR test automation. Enforce independent review on future PRs.
