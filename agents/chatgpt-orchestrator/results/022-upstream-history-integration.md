# Upstream history integration record

Date: 2026-12-12

## Repositories and revisions

- Fork: `Piroman1200/Analog-SDR-FPV`
- Upstream: `Auburn/fpvDROID`
- Imported upstream tip: `5c881b44bdfdddbe3c94f30bffd0a396674791ba`
- Integration commit: `81a355cb24ed15b435da7a1654a0cc353b544220`
- Integration commit parents, in order:
  1. Upstream tip `5c881b44bdfdddbe3c94f30bffd0a396674791ba`
  2. Fork main before the integration `a20b3bf21a5e84c01ebb7588a36f7843d12d4bcc`

## Corrective ancestry merge

The initial PR #91 merge produced commit `4d84bddc7059f71e52821c1af6c82c5fef4b8b98` with only the previous main commit as parent. Although GitHub marked PR #91 merged, that commit did not make the upstream integration commit reachable from main.

A corrective merge commit was therefore prepared:

- Commit: `9babe0b82bc9eab182952517ad339f68a020648a`
- First parent: `4d84bddc7059f71e52821c1af6c82c5fef4b8b98`
- Second parent: `81a355cb24ed15b435da7a1654a0cc353b544220`
- Tree: `88a6f8d9b3ee1130985ad2eca643b11b11c092cd`, identical to the current fork main tree at preparation time.

The corrective commit deliberately preserves the current main tree, including the already-merged FUS-008 and UP-001 work. It changes no application source files; its purpose is to connect the reviewed upstream integration history to the current fork history without reverting later fork work.

This commit must be merged into main through a normal two-parent merge commit. Verify the resulting main commit has both the current main parent and the corrective branch parent, and that the imported upstream tip is an ancestor of main. Do not squash this history-preservation PR.
