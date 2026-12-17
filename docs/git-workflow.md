# Git and integration workflow

## One shared integration branch

`main` is the repository's shared integration and testing baseline. **There is no separate testing, integration, staging or QA branch.** Every accepted pull request is merged into `main` so changes can be tested together against the current combined codebase.

Feature branches are temporary isolation for implementation and review, not long-lived integration targets. Do not create or wait for a testing branch. Do not keep a pull request open merely because combined testing is expected to happen after merge.

## Pull-request lifecycle

1. **Implement:** make the change on a dedicated, focused branch. Keep the branch current with `main` and avoid unrelated changes.
2. **Verify before merge:** build and run relevant automated tests on the exact PR head. Fix actionable failures. Obtain required independent review and satisfy repository-required checks and branch protections. A PR author must not approve their own PR.
3. **Integrate:** once software-level merge gates pass, mark the PR ready for review if it is still a draft, then merge it into `main`. Do not wait for physical-hardware testing that can only be performed after integration.
4. **Test together:** use `main` as the combined integration baseline. Run cross-feature, device, replay and hardware tests against the merged commit as applicable.
5. **Correct regressions:** if integration testing finds a defect, create a focused follow-up branch and PR targeting `main`; verify and merge that fix using the same process.

## What must pass before merge

- The change is implemented to the agreed software scope; no known, actionable source defect is being deferred just to merge.
- Relevant automated build and test checks pass on the exact PR head, or a verified external CI/service limitation is documented and handled according to repository protections.
- Required independent review and required repository checks are satisfied.
- The PR description states what was tested, what was not tested, and any remaining hardware/environment-dependent acceptance.

A PR is not merge-ready merely because it compiles or because testing is desired. Conversely, **hardware-only validation is not a reason to leave an otherwise software-ready PR in draft or unmerged**. Record it as post-merge acceptance and test it on `main`. Do not describe a hardware-dependent feature as hardware-validated until that test has actually happened.

If a required software check, review, security gate or branch protection is genuinely blocking, resolve it or report the exact blocker; do not bypass it. If the remaining work is implementation rather than external validation, keep the PR in progress and finish the implementation before merge.

## Draft status

Use draft status only while implementation is actively incomplete or the author explicitly does not want review to begin. Do not use draft status as a substitute for a testing branch, as a holding area for post-merge hardware testing, or to postpone integration after merge gates are satisfied.

## Branch discipline

- Never commit directly to `main`, force-push, overwrite another contributor's branch or bypass branch protection.
- Every PR targets `main` unless the repository owner explicitly changes this policy.
- Keep PRs focused and independently reviewable. Dependencies should be merged in dependency order; then rebase/update dependent work against the newly integrated `main`.
- After merge, report the merge commit and the exact `main` revision used for combined testing.
- Do not claim that merging itself proves runtime, hardware, latency or performance acceptance.

This document is the detailed workflow source of truth. `AGENTS.md`, `CONTRIBUTING.md`, `README.md` and `agents/DISPATCH.md` summarize and link to it.
