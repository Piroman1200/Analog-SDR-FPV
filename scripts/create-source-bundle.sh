#!/usr/bin/env bash
# Package checked-out source, including exact nested submodule contents.
set -euo pipefail
ROOT=$(git rev-parse --show-toplevel)
OUT=${1:-"$ROOT/dist/fpvdroid-source.tar.gz"}
mkdir -p "$(dirname "$OUT")"
OUT=$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
git -C "$ROOT" submodule status --recursive > "$TMP/submodules.txt"
if grep -Eq '^[+-U]' "$TMP/submodules.txt"; then
  echo "Submodules are not checked out at their recorded gitlink commits:" >&2
  cat "$TMP/submodules.txt" >&2
  exit 1
fi
{
  echo "fpvDROID corresponding-source bundle"
  echo "Repository: $(git -C "$ROOT" remote get-url origin)"
  echo "Commit: $(git -C "$ROOT" rev-parse HEAD)"
  echo
  echo "Pinned submodules (recursive):"
  cat "$TMP/submodules.txt"
  echo
  echo "Build instructions: docs/development.md"
  echo "Third-party notices: THIRD_PARTY_NOTICES.md"
} > "$TMP/SOURCE-BUNDLE-MANIFEST.txt"
TAR="$TMP/source.tar"
tar -C "$ROOT" --exclude-vcs --exclude='./dist' --exclude='./build' \
  --exclude='./build-*' --exclude='./android/.gradle' --exclude='./.idea' \
  --exclude='./android/app/build' -cf "$TAR" .
tar -rf "$TAR" -C "$TMP" SOURCE-BUNDLE-MANIFEST.txt
gzip -n -c "$TAR" > "$OUT"
echo "Created $OUT"
