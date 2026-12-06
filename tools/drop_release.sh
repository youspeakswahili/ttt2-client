#!/bin/bash
# Hands a release to GitHub to be signed and published (.github/workflows/publish-release.yml): one commit on the
# branch "release-drop" with the workflow, the version, the commit to tag, the notes and the unsigned package.
# With RELEASE_KEY=<path to release-signing.key> the package is signed here and checked as the client checks it; GitHub
# then only checks and publishes it (the key never leaves this machine). Without it GitHub signs (repo secret).
# usage: [RELEASE_KEY=...] drop_release.sh <version, e.g. 0.5.31> [unsigned zip]
set -euo pipefail
V=$1-alpha
CL=$(cd "$(dirname "$0")/.." && pwd)
ZIP=${2:-/mnt/attach/outputs/TTT2-Client-$V-unsigned.zip}
NOTES="$CL/notes/$V.md"
[ -f "$ZIP" ] && [ -f "$NOTES" ] || { echo "need $ZIP and $NOTES"; exit 1; }
TARGET=$(git -C "$CL" rev-parse alpha)
[ "$(git -C "$CL" ls-remote origin refs/heads/alpha | cut -f1)" = "$TARGET" ] || { echo "push alpha first (the tag goes on it)"; exit 1; }
grep -q "\"$V\"" "$CL/client/version.h" || { echo "client/version.h is not $V"; exit 1; }
W=$(mktemp -d)
git -C "$W" init -q
mkdir -p "$W/.github/workflows" "$W/release"
cp "$CL/.github/workflows/publish-release.yml" "$W/.github/workflows/"
echo "$V" > "$W/release/VERSION"
echo "$TARGET" > "$W/release/target"
cp "$NOTES" "$W/release/notes.md"
if [ -n "${RELEASE_KEY:-}" ]; then
  T=$(mktemp -d)
  (cd "$CL/tools/release" && go build -o "$T/release" .)
  unzip -q "$ZIP" -d "$T/pkg"
  "$T/release" -key "$RELEASE_KEY" -pubfile "$CL/client/update_key.h" -dir "$T/pkg/TTT2 Client" -version "$V" -out "$W/release/TTT2-Client-$V.zip"
  "$T/release" -verify "$W/release/TTT2-Client-$V.zip" -pubfile "$CL/client/update_key.h"
  rm -rf "$T"
else
  cp "$ZIP" "$W/release/"
fi
git -C "$W" add -A
git -C "$W" -c user.name="$(git -C "$CL" config user.name)" -c user.email="$(git -C "$CL" config user.email)" commit -q -m "Release $V (signed and published by .github/workflows/publish-release.yml)"
git -C "$W" push -f -q "$(git -C "$CL" remote get-url origin)" HEAD:refs/heads/release-drop
rm -rf "$W"
echo "dropped $V for $TARGET - https://github.com/youspeakswahili/ttt2-client/actions/workflows/publish-release.yml"
