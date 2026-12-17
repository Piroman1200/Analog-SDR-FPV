# Contributing

This repository is a fork of Auburn/fpvDROID. Preserve its history, notices and existing functionality.

## Workflow

1. Read `AGENTS.md` and the [Git and integration workflow](docs/git-workflow.md) before making changes.
2. For substantial work, open a GitHub issue or document a scoped task in `agents/*/orders/` (GitHub Issues are currently disabled in this repository).
3. Implement on a dedicated feature branch and open a focused PR targeting `main`. Do not commit directly to `main`.
4. Run relevant builds and automated tests on the exact PR head, fix actionable failures, and obtain the required independent review.
5. Once software merge gates pass, merge the PR into `main`. **There is no separate testing branch: `main` is the shared integration and testing baseline, and PRs are merged there so they can be tested together.**
6. Do not keep an otherwise merge-ready PR in draft or open solely to wait for physical-device/hardware testing. Record hardware validation as pending and perform it against the integrated `main` revision.
7. After merge, test the combined changes on `main`. Submit any integration fixes as focused follow-up PRs targeting `main`.
8. Document hardware tested, OS/kernel, driver/firmware versions and limitations. Do not claim hardware validation that was not performed.
9. Verify third-party provenance and licensing before reuse; update `THIRD_PARTY_NOTICES.md`.

Draft PRs are for actively incomplete implementation, not for reserving a change until a nonexistent testing branch is available. Required reviews, checks and branch protections must never be bypassed.

## Evidence

Separate VERIFIED FACTS, MEASURED RESULTS, ASSUMPTIONS and UNKNOWNs. Include exact device identifiers, source revisions, test commands and outcomes. When reporting integration testing, identify the exact merged `main` commit.

## Security

Do not publish credentials, tokens, private keys or exploitable vulnerability details in public issues or pull requests. Use GitHub's private vulnerability reporting if enabled.
